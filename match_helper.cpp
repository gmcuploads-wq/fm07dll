#include "match_helper.h"
#include <Windows.h>
#include <atomic>
#include <cstdint>
#include "MinHook.h"

#pragma comment(lib, "user32.lib")

namespace
{
    // Verified screen coordinates of the Split View button center
    // Tip: If 771, 632 was near the edge of the button, nudge by +/- 5..10 px toward the center
    constexpr int INIT_SPLIT_VIEW_SCREEN_X = 771;
    constexpr int INIT_SPLIT_VIEW_SCREEN_Y = 632;

    // Human MATCH_SCREEN constructor @ 0x006E10B0 (__thiscall, 4 stack args)
    typedef void* (__thiscall* HumanMatchScreenCtor_t)(
        void* thisPtr, uint32_t param2, uint8_t param3, uint8_t param4, int param5);
    HumanMatchScreenCtor_t fpHumanMatchScreenCtor = nullptr;

    std::atomic<bool> g_ClickInProgress{ false };
    bool g_HasBottomRightOffset = false;
    int  g_OffsetFromRight  = 0;
    int  g_OffsetFromBottom = 0;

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

    DWORD WINAPI DelayedVirtualClickThread(LPVOID /*lpParam*/)
    {
        // Wait for the match screen and bottom bar to finish rendering
        Sleep(1100);

        HWND hwnd = GetFMWindow();
        if (hwnd != nullptr)
        {
            RECT rc{};
            GetClientRect(hwnd, &rc);

            if (!g_HasBottomRightOffset)
            {
                POINT pt{ INIT_SPLIT_VIEW_SCREEN_X, INIT_SPLIT_VIEW_SCREEN_Y };
                ScreenToClient(hwnd, &pt);
                g_OffsetFromRight  = rc.right - pt.x;
                g_OffsetFromBottom = rc.bottom - pt.y;
                g_HasBottomRightOffset = true;
            }

            int clickX = rc.right - g_OffsetFromRight;
            int clickY = rc.bottom - g_OffsetFromBottom;

            LPARAM lParam = MAKELPARAM(clickX, clickY);
            PostMessageA(hwnd, WM_MOUSEMOVE, 0, lParam);
            Sleep(25);
            PostMessageA(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lParam);
            Sleep(45);
            PostMessageA(hwnd, WM_LBUTTONUP, 0, lParam);
        }

        g_ClickInProgress.store(false);
        return 0;
    }

    void* __fastcall Hooked_HumanMatchScreenCtor(
        void* thisPtr, void* /*edx*/, uint32_t param2, uint8_t param3, uint8_t param4, int param5)
    {
        void* result = fpHumanMatchScreenCtor(thisPtr, param2, param3, param4, param5);

        bool expected = false;
        if (g_ClickInProgress.compare_exchange_strong(expected, true))
        {
            HANDLE hThread = CreateThread(nullptr, 0, DelayedVirtualClickThread, nullptr, 0, nullptr);
            if (hThread != nullptr)
            {
                CloseHandle(hThread);
            }
            else
            {
                g_ClickInProgress.store(false);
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

