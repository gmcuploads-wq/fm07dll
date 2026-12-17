#include "match_helper.h"
#include <Windows.h>
#include <atomic>
#include <cstdint>
#include "MinHook.h"

#pragma comment(lib, "user32.lib")

namespace
{
    // Exact client coordinates inside the FM 2007 window:
    // Play button:       Screen (1047, 292) -> Client (693, 32)
    // Split View button: Screen (771, 632)  -> Client (417, 372)
    constexpr int SPLIT_VIEW_CLIENT_X = 417;
    constexpr int SPLIT_VIEW_CLIENT_Y = 372;

    constexpr int PLAY_BUTTON_CLIENT_X = 693;
    constexpr int PLAY_BUTTON_CLIENT_Y = 32;

    // Human MATCH_SCREEN constructor @ 0x006E10B0 (__thiscall, 4 stack args)
    typedef void* (__thiscall* HumanMatchScreenCtor_t)(
        void* thisPtr, uint32_t param2, uint8_t param3, uint8_t param4, int param5);
    HumanMatchScreenCtor_t fpHumanMatchScreenCtor = nullptr;

    std::atomic<bool> g_ClickInProgress{ false };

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
        Sleep(25);
        PostMessageA(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lParam);
        Sleep(45);
        PostMessageA(hwnd, WM_LBUTTONUP, 0, lParam);
    }

    DWORD WINAPI DelayedVirtualClickThread(LPVOID /*lpParam*/)
    {
        // Wait for the match screen and controls to finish rendering
        Sleep(1100);

        HWND hwnd = GetFMWindow();
        if (hwnd != nullptr)
        {
            // Step 1: Switch to Split View once
            VirtualClickClient(hwnd, SPLIT_VIEW_CLIENT_X, SPLIT_VIEW_CLIENT_Y);

            // Step 2: Wait briefly for Split View layout to settle, then click Play once
            Sleep(300);
            VirtualClickClient(hwnd, PLAY_BUTTON_CLIENT_X, PLAY_BUTTON_CLIENT_Y);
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
