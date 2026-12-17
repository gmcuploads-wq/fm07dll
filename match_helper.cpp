#include "match_helper.h"
#include <Windows.h>
#include <cstdint>
#include "MinHook.h"

#pragma comment(lib, "user32.lib")

namespace
{
    constexpr int SPLIT_VIEW_X = 763;
    constexpr int SPLIT_VIEW_Y = 632;

    typedef void(__thiscall* UpdateMatchLayout_t)(void* thisPtr, char isMatchActive);
    UpdateMatchLayout_t fpUpdateMatchLayout = nullptr;

    void* g_LastClickedMatchScreen = nullptr;

    BOOL CALLBACK FindGameWindowProc(HWND hwnd, LPARAM lParam)
    {
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid == GetCurrentProcessId() && IsWindowVisible(hwnd))
        {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            // Ignore tiny hidden/IME helper windows; pick the main game window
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

    DWORD WINAPI DelayedClickThread(LPVOID /*lpParam*/)
    {
        // Wait for the match screen and bottom bar to finish rendering
        Sleep(600);

        HWND hwnd = GetFMWindow();
        if (hwnd != nullptr)
        {
            POINT targetPos{ SPLIT_VIEW_X, SPLIT_VIEW_Y };
            ClientToScreen(hwnd, &targetPos);

            // Move cursor to Split View button and leave it there briefly so you can see where it lands
            SetCursorPos(targetPos.x, targetPos.y);
            Sleep(80);

            mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
            Sleep(50);
            mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
        }
        return 0;
    }

    void __fastcall Hooked_UpdateMatchLayout(void* thisPtr, void* /*edx*/, char isMatchActive)
    {
        fpUpdateMatchLayout(thisPtr, isMatchActive);

        // Trigger once per MATCH_SCREEN instance regardless of pre-match (0) or live (1) state
        if (thisPtr != nullptr && thisPtr != g_LastClickedMatchScreen)
        {
            g_LastClickedMatchScreen = thisPtr;
            HANDLE hThread = CreateThread(nullptr, 0, DelayedClickThread, nullptr, 0, nullptr);
            if (hThread != nullptr)
            {
                CloseHandle(hThread);
            }
        }
    }
}

void InitMatchHelperHooks()
{
    LPVOID pTarget = reinterpret_cast<LPVOID>(0x006DEEF0);
    if (MH_CreateHook(pTarget, &Hooked_UpdateMatchLayout, reinterpret_cast<LPVOID*>(&fpUpdateMatchLayout)) == MH_OK)
    {
        MH_EnableHook(pTarget);
    }
}
