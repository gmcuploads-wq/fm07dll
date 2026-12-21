#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "match_helper.h"
#include "config.h"
#include <Windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdarg>
#include <cmath>
#include <string>
#include "MinHook.h"

#pragma comment(lib, "user32.lib")

namespace
{
    // Exact fm.exe-calibrated client coordinates
    constexpr int RATINGS_CLIENT_X = 47;
    constexpr int RATINGS_CLIENT_Y = 300;

    constexpr int PLAY_BUTTON_CLIENT_X = 43;
    constexpr int PLAY_BUTTON_CLIENT_Y = 575;

    // FM 2007 calendar globals (from verified memory map)
    constexpr uintptr_t ADDR_DAY_OF_YEAR  = 0x0183FFD8; // int16_t
    constexpr uintptr_t ADDR_CURRENT_YEAR = 0x0183FFDA; // int16_t

    // Match Engine addresses (fm_patched.exe)
    constexpr uintptr_t ADDR_HUMAN_MATCH_SCREEN_CTOR = 0x006E10B0;
    constexpr uintptr_t ADDR_BALL_SET_INCIDENT       = 0x00A5C340; // FUN_00a5c340
    constexpr uintptr_t ADDR_PROCESS_GOAL            = 0x00A15020; // FUN_00a15020

    constexpr uint32_t ME_STRAY_OFFSIDE = 0x200;

    // ~10 pitch units = 1 meter. Vanilla FM07 checks a 300-unit (~30-yard) Y-only box,
    // flagging passive attackers on the far side of the penalty area.
    // 95 units (~9.5m) 2D radius still flags players near the shot/cross path or GK line.
    constexpr int MAX_PASSIVE_OFFSIDE_DIST_SQ = 95 * 95;

    typedef void* (__thiscall* HumanMatchScreenCtor_t)(
        void* thisPtr, uint32_t param2, uint8_t param3, uint8_t param4, int param5);
    HumanMatchScreenCtor_t fpHumanMatchScreenCtor = nullptr;

    typedef int (__thiscall* BallSetIncident_t)(
        void* thisPtr, int param_2, int param_3, int param_4,
        uint32_t param_5, uint32_t param_6, void* param_7, int param_8,
        char param_9, uint8_t param_10, int param_11);
    BallSetIncident_t fpBallSetIncident = nullptr;

    typedef void (__thiscall* ProcessGoal_t)(
        void* thisPtr, uint32_t teamPtr, uint8_t isDisallowed);
    ProcessGoal_t fpProcessGoal = nullptr;

    std::atomic<uint32_t> g_LastTriggeredMatchDate{ 0xFFFFFFFF };

    bool IsSafeReadPtr(const void* ptr, size_t bytes)
    {
        uintptr_t addr = reinterpret_cast<uintptr_t>(ptr);
        if (addr < 0x10000 || addr > 0x7FFEFFFF || bytes == 0 || addr > UINTPTR_MAX - bytes) {
            return false;
        }

        uintptr_t cur = addr;
        uintptr_t end = addr + bytes;
        while (cur < end) {
            MEMORY_BASIC_INFORMATION mbi{};
            if (VirtualQuery(reinterpret_cast<const void*>(cur), &mbi, sizeof(mbi)) == 0) {
                return false;
            }
            if (mbi.State != MEM_COMMIT) {
                return false;
            }

            DWORD prot = mbi.Protect & 0xFF;
            bool readable = (prot == PAGE_READONLY || prot == PAGE_READWRITE ||
                             prot == PAGE_WRITECOPY || prot == PAGE_EXECUTE_READ ||
                             prot == PAGE_EXECUTE_READWRITE || prot == PAGE_EXECUTE_WRITECOPY);
            if (!readable) {
                return false;
            }

            uintptr_t regionEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
            if (regionEnd <= cur) {
                return false;
            }
            cur = regionEnd;
        }
        return true;
    }

    void LogOffsideDebug(const char* fmt, ...)
    {
        if (!g_Config.DebugLogging) return;

        static std::string logPath = []() {
            char exePath[MAX_PATH] = { 0 };
            GetModuleFileNameA(nullptr, exePath, MAX_PATH);
            std::string dir(exePath);
            size_t pos = dir.find_last_of("\\/");
            if (pos != std::string::npos) dir = dir.substr(0, pos + 1);
            return dir + "fm07_offside_debug.log";
        }();

        FILE* f = nullptr;
        if (fopen_s(&f, logPath.c_str(), "a") == 0 && f != nullptr)
        {
            va_list args;
            va_start(args, fmt);
            vfprintf(f, fmt, args);
            va_end(args);
            fclose(f);
        }
    }

    int __fastcall Hooked_BallSetIncident(
        void* thisPtr, void* /*edx*/, int param_2, int param_3, int param_4,
        uint32_t param_5, uint32_t param_6, void* param_7, int param_8,
        char param_9, uint8_t param_10, int param_11)
    {
        if (g_Config.FixPassiveOffside && IsSafeReadPtr(thisPtr, 0x68))
        {
            uintptr_t objAddr   = reinterpret_cast<uintptr_t>(thisPtr);
            uintptr_t matchAddr = *reinterpret_cast<uintptr_t*>(objAddr + 0x64);

            // Must cover up to +0x5FBB0 (+4 = 0x5FBB4) for ballX / ballY reads in Case 2
            if (IsSafeReadPtr(reinterpret_cast<void*>(matchAddr), 0x5FBB4))
            {
                uintptr_t activeBall = *reinterpret_cast<uintptr_t*>(matchAddr + 0x5F21C);

                // Case 1: Stray offside tag (0x200) being stamped onto a non-ball player
                if (param_5 == ME_STRAY_OFFSIDE && objAddr != activeBall)
                {
                    int playerX = *reinterpret_cast<int*>(objAddr + 0x44);
                    int playerY = *reinterpret_cast<int*>(objAddr + 0x48);
                    int destX   = *reinterpret_cast<int*>(matchAddr + 0x5F2D0);
                    int destY   = *reinterpret_cast<int*>(matchAddr + 0x5F2D4);

                    int dx = playerX - destX;
                    int dy = playerY - destY;
                    int distSq = dx * dx + dy * dy;

                    if (distSq > MAX_PASSIVE_OFFSIDE_DIST_SQ)
                    {
                        LogOffsideDebug("[OffsideFix] Suppressed passive ME_STRAY_OFFSIDE on player=0x%08X (dist=%d units)\n",
                            static_cast<uint32_t>(objAddr),
                            static_cast<int>(std::sqrt(static_cast<double>(distSq))));
                        return 0;
                    }
                }

                // Case 2: Ball object latching a pending offside player pointer (param_7)
                if (objAddr == activeBall && param_7 != nullptr && IsSafeReadPtr(param_7, 0x4C))
                {
                    uintptr_t offsidePlayer = reinterpret_cast<uintptr_t>(param_7);
                    int playerX = *reinterpret_cast<int*>(offsidePlayer + 0x44);
                    int playerY = *reinterpret_cast<int*>(offsidePlayer + 0x48);
                    int ballX   = *reinterpret_cast<int*>(matchAddr + 0x5FBAC);
                    int ballY   = *reinterpret_cast<int*>(matchAddr + 0x5FBB0);

                    int dx = playerX - ballX;
                    int dy = playerY - ballY;
                    int distSq = dx * dx + dy * dy;

                    if (distSq > MAX_PASSIVE_OFFSIDE_DIST_SQ)
                    {
                        LogOffsideDebug("[OffsideFix] Cleared passive offsidePlayer=0x%08X on ball touch (dist=%d units)\n",
                            static_cast<uint32_t>(offsidePlayer),
                            static_cast<int>(std::sqrt(static_cast<double>(distSq))));
                        param_7 = nullptr;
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
        if (g_Config.DebugLogging && IsSafeReadPtr(thisPtr, 0x5F260))
        {
            uintptr_t matchAddr = reinterpret_cast<uintptr_t>(thisPtr);
            uintptr_t ballAddr  = *reinterpret_cast<uintptr_t*>(matchAddr + 0x5F21C);
            uint32_t incidentId = IsSafeReadPtr(reinterpret_cast<void*>(ballAddr), 0x94)
                ? *reinterpret_cast<uint32_t*>(ballAddr + 0x90)
                : 0;
            int tick = *reinterpret_cast<int*>(matchAddr + 0x5F254);

            LogOffsideDebug("[GoalEvent] tick=%d team=0x%08X disallowed=%u ballIncident=0x%X\n",
                tick, teamPtr, isDisallowed, incidentId);
        }

        fpProcessGoal(thisPtr, teamPtr, isDisallowed);
    }

    uint32_t GetCurrentMatchDateKey()
    {
        int16_t day  = *reinterpret_cast<const int16_t*>(ADDR_DAY_OF_YEAR);
        int16_t year = *reinterpret_cast<const int16_t*>(ADDR_CURRENT_YEAR);
        return (static_cast<uint32_t>(static_cast<uint16_t>(year)) << 16) |
                static_cast<uint32_t>(static_cast<uint16_t>(day));
    }

    BOOL CALLBACK FindGameWindowProc(HWND hwnd, LPARAM lParam)
    {
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid == GetCurrentProcessId() && IsWindowVisible(hwnd) && !IsIconic(hwnd))
        {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            if (rc.right >= 640 && rc.bottom >= 480)
            {
                *reinterpret_cast<HWND*>(lParam) = hwnd;
                return FALSE;
            }
        }
        return TRUE;
    }

    HWND GetFMWindow()
    {
        HWND hwnd = nullptr;
        EnumWindows(FindGameWindowProc, reinterpret_cast<LPARAM>(&hwnd));
        return hwnd;
    }

    void HardwareClickClient(HWND hwnd, int clientX, int clientY)
    {
        if (!IsWindow(hwnd) || !IsWindowVisible(hwnd) || IsIconic(hwnd))
        {
            return;
        }

        POINT oldPos{};
        GetCursorPos(&oldPos);

        POINT targetPos{ clientX, clientY };
        ClientToScreen(hwnd, &targetPos);

        if (GetForegroundWindow() != hwnd)
        {
            SetForegroundWindow(hwnd);
            Sleep(50);
        }

        SetCursorPos(targetPos.x, targetPos.y);
        Sleep(30);

        INPUT inputs[2]{};
        inputs[0].type = INPUT_MOUSE;
        inputs[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;

        inputs[1].type = INPUT_MOUSE;
        inputs[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;

        SendInput(1, &inputs[0], sizeof(INPUT));
        Sleep(40);
        SendInput(1, &inputs[1], sizeof(INPUT));
        Sleep(20);

        SetCursorPos(oldPos.x, oldPos.y);
    }

    DWORD WINAPI DelayedVirtualClickThread(LPVOID /*lpParam*/)
    {
        Sleep(1200);

        HWND hwnd = GetFMWindow();
        if (hwnd != nullptr && GetForegroundWindow() == hwnd)
        {
            HardwareClickClient(hwnd, PLAY_BUTTON_CLIENT_X, PLAY_BUTTON_CLIENT_Y);
            Sleep(350);
            HardwareClickClient(hwnd, RATINGS_CLIENT_X, RATINGS_CLIENT_Y);
        }

        return 0;
    }

    void* __fastcall Hooked_HumanMatchScreenCtor(
        void* thisPtr, void* /*edx*/, uint32_t param2, uint8_t param3, uint8_t param4, int param5)
    {
        void* result = fpHumanMatchScreenCtor(thisPtr, param2, param3, param4, param5);

        if (g_Config.AutoSplitViewPlay)
        {
            uint32_t todayKey = GetCurrentMatchDateKey();
            uint32_t prevKey  = g_LastTriggeredMatchDate.exchange(todayKey);

            // Strictly trigger ONCE per match day — returning from Tactics/Team Talk will NOT re-trigger
            if (todayKey != prevKey)
            {
                HANDLE hThread = CreateThread(nullptr, 0, DelayedVirtualClickThread, nullptr, 0, nullptr);
                if (hThread != nullptr)
                {
                    CloseHandle(hThread);
                }
            }
        }

        return result;
    }
}

void InitMatchHelperHooks()
{
    if (!g_Config.AutoSplitViewPlay) return;

    LPVOID pTarget = reinterpret_cast<LPVOID>(ADDR_HUMAN_MATCH_SCREEN_CTOR);
    if (MH_CreateHook(pTarget, &Hooked_HumanMatchScreenCtor, reinterpret_cast<LPVOID*>(&fpHumanMatchScreenCtor)) == MH_OK)
    {
        MH_EnableHook(pTarget);
    }
}

void InitOffsideFixHooks()
{
    if (g_Config.FixPassiveOffside)
    {
        LPVOID pBallIncident = reinterpret_cast<LPVOID>(ADDR_BALL_SET_INCIDENT);
        if (MH_CreateHook(pBallIncident, &Hooked_BallSetIncident, reinterpret_cast<LPVOID*>(&fpBallSetIncident)) == MH_OK)
        {
            MH_EnableHook(pBallIncident);
        }
    }

    if (g_Config.DebugLogging)
    {
        LPVOID pProcessGoal = reinterpret_cast<LPVOID>(ADDR_PROCESS_GOAL);
        if (MH_CreateHook(pProcessGoal, &Hooked_ProcessGoal, reinterpret_cast<LPVOID*>(&fpProcessGoal)) == MH_OK)
        {
            MH_EnableHook(pProcessGoal);
        }
    }
}


