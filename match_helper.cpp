#include "match_helper.h"
#include <Windows.h>
#include <atomic>
#include <cstdint>
#include "MinHook.h"

#pragma comment(lib, "user32.lib")

namespace
{
    // Exact client coordinates inside FM 2007 window (read while FM 2007 is focused):
    // Split View: Screen (771, 632) - Origin (300, 226) = Client (471, 406)
    // Play:       Screen (762, 785) - Origin (300, 226) = Client (462, 559)
    constexpr int SPLIT_VIEW_CLIENT_X = 471;
    constexpr int SPLIT_VIEW_CLIENT_Y = 406;

    constexpr int PLAY_BUTTON_CLIENT_X = 462;
    constexpr int PLAY_BUTTON_CLIENT_Y = 559;

    // FM 2007 calendar globals (from verified memory map)
    constexpr uintptr_t ADDR_DAY_OF_YEAR  = 0x0183FFD8; // int16_t
    constexpr uintptr_t ADDR_CURRENT_YEAR = 0x0183FFDA; // int16_t

    // Human MATCH_SCREEN constructor @ 0x006E10B0 (__thiscall, 4 stack args)
    typedef void* (__thiscall* HumanMatchScreenCtor_t)(
        void* thisPtr, uint32_t param2, uint8_t param3, uint8_t param4, int param5);
    HumanMatchScreenCtor_t fpHumanMatchScreenCtor = nullptr;

    std::atomic<uint32_t> g_LastTriggeredMatchDate{ 0xFFFFFFFF };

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

    void VirtualClickClient(HWND hwnd, int clientX, int clientY)
    {
        LPARAM lParam = MAKELPARAM(clientX, clientY);
        PostMessageA(hwnd, WM_MOUSEMOVE, 0, lParam);
        PostMessageA(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lParam);
        Sleep(40);
        PostMessageA(hwnd, WM_LBUTTONUP, 0, lParam);
    }

    DWORD WINAPI DelayedVirtualClickThread(LPVOID /*lpParam*/)
    {
        // Wait for match screen to finish initial render
        Sleep(1200);

        HWND hwnd = GetFMWindow();
        if (hwnd != nullptr)
        {
            // Step 1: Switch to Split View once
            VirtualClickClient(hwnd, SPLIT_VIEW_CLIENT_X, SPLIT_VIEW_CLIENT_Y);

            // Step 2: Click Play once after Split View switches
            Sleep(350);
            VirtualClickClient(hwnd, PLAY_BUTTON_CLIENT_X, PLAY_BUTTON_CLIENT_Y);
        }

        return 0;
    }

    void* __fastcall Hooked_HumanMatchScreenCtor(
        void* thisPtr, void* /*edx*/, uint32_t param2, uint8_t param3, uint8_t param4, int param5)
    {
        void* result = fpHumanMatchScreenCtor(thisPtr, param2, param3, param4, param5);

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

        return result;
    }
}

void InitMatchHelperHooks()
{
    LPVOID pTarget = reinterpret_cast<LPVOID>(0x006E10B0);
    if (MH_CreateHook(pTarget, &Hooked_HumanMatchScreenCtor, reinterpret_cast<LPVOID*>(&fpHumanMatchScreenCtor)) == MH_OK)
    {
        MH_EnableHook(pTarget);
    }
}
