#include "match_helper.h"
#include <Windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cmath>
#include "MinHook.h"

#pragma comment(lib, "user32.lib")

namespace
{
    // Existing UI automation constants & globals
    constexpr int RATINGS_CLIENT_X = 47;
    constexpr int RATINGS_CLIENT_Y = 300;
    constexpr int PLAY_BUTTON_CLIENT_X = 43;
    constexpr int PLAY_BUTTON_CLIENT_Y = 575;

    constexpr uintptr_t ADDR_DAY_OF_YEAR  = 0x0183FFD8; // int16_t
    constexpr uintptr_t ADDR_CURRENT_YEAR = 0x0183FFDA; // int16_t

    // Match Engine addresses (fm_patched.exe)
    constexpr uintptr_t ADDR_HUMAN_MATCH_SCREEN_CTOR = 0x006E10B0;
    constexpr uintptr_t ADDR_BALL_SET_INCIDENT       = 0x00A5C340; // FUN_00a5c340
    constexpr uintptr_t ADDR_PROCESS_GOAL            = 0x00A15020; // FUN_00a15020

    constexpr uint32_t ME_STRAY_OFFSIDE = 0x200;

    // Maximum distance (in pitch units; ~10 units = 1 meter) for a non-touching
    // offside player to be judged "interfering with play"
    constexpr int MAX_PASSIVE_OFFSIDE_DIST = 95; // ~9.5 meters (replaces vanilla 300-unit Y-only check)

    // Toggleable via config or default enabled
    bool g_FixPassiveOffside   = true;
    bool g_LogGoalDecisions    = true;

    typedef void* (__thiscall* HumanMatchScreenCtor_t)(
        void* thisPtr, uint32_t param2, uint8_t param3, uint8_t param4, int param5);
    HumanMatchScreenCtor_t fpHumanMatchScreenCtor = nullptr;

    // int __thiscall FUN_00a5c340(void* ballOrPlayer, int param_2, int x, int y,
    //   uint32_t actionId1, uint32_t actionId2, void* offsidePlayer, int priority,
    //   char flag1, uint8_t flag2, int margin)
    typedef int (__thiscall* BallSetIncident_t)(
        void* thisPtr, int param_2, int param_3, int param_4,
        uint32_t param_5, uint32_t param_6, void* param_7, int param_8,
        char param_9, uint8_t param_10, int param_11);
    BallSetIncident_t fpBallSetIncident = nullptr;

    // void __thiscall FUN_00a15020(void* matchEngine, uint32_t teamPtr, uint8_t isDisallowed)
    typedef void (__thiscall* ProcessGoal_t)(
        void* thisPtr, uint32_t teamPtr, uint8_t isDisallowed);
    ProcessGoal_t fpProcessGoal = nullptr;

    std::atomic<uint32_t> g_LastTriggeredMatchDate{ 0xFFFFFFFF };

    void LogMatchDebug(const char* fmt, ...)
    {
        if (!g_LogGoalDecisions) return;
        char buf[512];
        va_list args;
        va_start(args, fmt);
        vsnprintf(buf, sizeof(buf), fmt, args);
        va_end(args);
        OutputDebugStringA(buf);
    }

    int __fastcall Hooked_BallSetIncident(
        void* thisPtr, void* /*edx*/, int param_2, int param_3, int param_4,
        uint32_t param_5, uint32_t param_6, void* param_7, int param_8,
        char param_9, uint8_t param_10, int param_11)
    {
        if (g_FixPassiveOffside && thisPtr != nullptr)
        {
            uintptr_t objAddr   = reinterpret_cast<uintptr_t>(thisPtr);
            uintptr_t matchAddr = *reinterpret_cast<uintptr_t*>(objAddr + 0x64); // +100
            if (matchAddr != 0)
            {
                uintptr_t activeBall = *reinterpret_cast<uintptr_t*>(matchAddr + 0x5F21C);

                // Case A: Direct ME_STRAY_OFFSIDE (0x200) latch from FUN_00a8fa90 / FUN_00a9e580
                if (param_5 == ME_STRAY_OFFSIDE && objAddr != activeBall)
                {
                    int playerX = *reinterpret_cast<int*>(objAddr + 0x44);
                    int playerY = *reinterpret_cast<int*>(objAddr + 0x48);
                    int destX   = *reinterpret_cast<int*>(matchAddr + 0x5F2D0);
                    int destY   = *reinterpret_cast<int*>(matchAddr + 0x5F2D4);

                    int dx = playerX - destX;
                    int dy = playerY - destY;
                    int distSq = dx * dx + dy * dy;

                    if (distSq > (MAX_PASSIVE_OFFSIDE_DIST * MAX_PASSIVE_OFFSIDE_DIST))
                    {
                        LogMatchDebug("[fm07dll] Suppressed passive ME_STRAY_OFFSIDE (dist=%d > %d)\n",
                            static_cast<int>(std::sqrt(static_cast<double>(distSq))), MAX_PASSIVE_OFFSIDE_DIST);
                        return 0;
                    }
                }

                // Case B: Ball object receiving a pending offside player pointer (param_7 != nullptr)
                if (objAddr == activeBall && param_7 != nullptr)
                {
                    uintptr_t offsidePlayer = reinterpret_cast<uintptr_t>(param_7);
                    int playerX = *reinterpret_cast<int*>(offsidePlayer + 0x44);
                    int playerY = *reinterpret_cast<int*>(offsidePlayer + 0x48);
                    int ballX   = *reinterpret_cast<int*>(matchAddr + 0x5FBAC);
                    int ballY   = *reinterpret_cast<int*>(matchAddr + 0x5FBB0);

                    int dx = playerX - ballX;
                    int dy = playerY - ballY;
                    if ((dx * dx + dy * dy) > (MAX_PASSIVE_OFFSIDE_DIST * MAX_PASSIVE_OFFSIDE_DIST))
                    {
                        param_7 = nullptr; // Clear passive offside player so ball doesn't lock 0x200
                    }
                }
            }
        }

        return fpBallSetIncident(
            thisPtr, param_2, param_3, param_4,
            param_5, param_6, param_7, param_8,
            param_9, param_10, param_11);
    }

    void __fastcall Hooked_ProcessGoal(
        void* thisPtr, void* /*edx*/, uint32_t teamPtr, uint8_t isDisallowed)
    {
        if (g_LogGoalDecisions && thisPtr != nullptr)
        {
            uintptr_t matchAddr = reinterpret_cast<uintptr_t>(thisPtr);
            uintptr_t ballAddr  = *reinterpret_cast<uintptr_t*>(matchAddr + 0x5F21C);
            uint32_t incidentId = ballAddr ? *reinterpret_cast<uint32_t*>(ballAddr + 0x90) : 0;
            int tick            = *reinterpret_cast<int*>(matchAddr + 0x5F254);

            LogMatchDebug("[fm07dll] ProcessGoal tick=%d team=0x%08X disallowed=%u ballIncident=0x%X\n",
                tick, teamPtr, isDisallowed, incidentId);
        }

        fpProcessGoal(thisPtr, teamPtr, isDisallowed);
    }

    // ... [Keep existing GetCurrentMatchDateKey, FindGameWindowProc, GetFMWindow,
    //      HardwareClickClient, DelayedVirtualClickThread, Hooked_HumanMatchScreenCtor] ...
}

void InitMatchHelperHooks()
{
    LPVOID pScreenCtor = reinterpret_cast<LPVOID>(ADDR_HUMAN_MATCH_SCREEN_CTOR);
    if (MH_CreateHook(pScreenCtor, &Hooked_HumanMatchScreenCtor, reinterpret_cast<LPVOID*>(&fpHumanMatchScreenCtor)) == MH_OK)
    {
        MH_EnableHook(pScreenCtor);
    }

    LPVOID pBallIncident = reinterpret_cast<LPVOID>(ADDR_BALL_SET_INCIDENT);
    if (MH_CreateHook(pBallIncident, &Hooked_BallSetIncident, reinterpret_cast<LPVOID*>(&fpBallSetIncident)) == MH_OK)
    {
        MH_EnableHook(pBallIncident);
    }

    LPVOID pProcessGoal = reinterpret_cast<LPVOID>(ADDR_PROCESS_GOAL);
    if (MH_CreateHook(pProcessGoal, &Hooked_ProcessGoal, reinterpret_cast<LPVOID*>(&fpProcessGoal)) == MH_OK)
    {
        MH_EnableHook(pProcessGoal);
    }
}
