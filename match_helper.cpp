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
            *reinterpret_cast<HWND*>(lParam) = hwnd;
            return FALSE;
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
        // Wait briefly so FM 2007 finishes rendering the match screen hitboxes
        Sleep(120);

        HWND hwnd = GetFMWindow();
        if (hwnd != nullptr)
        {
            LPARAM lParam = MAKELPARAM(SPLIT_VIEW_X, SPLIT_VIEW_Y);
            PostMessageA(hwnd, WM_MOUSEMOVE, 0, lParam);
            PostMessageA(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lParam);
            Sleep(20);
            PostMessageA(hwnd, WM_LBUTTONUP, 0, lParam);
        }
        return 0;
    }

    void __fastcall Hooked_UpdateMatchLayout(void* thisPtr, void* /*edx*/, char isMatchActive)
    {
        fpUpdateMatchLayout(thisPtr, isMatchActive);

        // Trigger once per match when the active match screen opens
        if (thisPtr != nullptr && isMatchActive != 0 && thisPtr != g_LastClickedMatchScreen)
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
