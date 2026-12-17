#include "match_helper.h"
#include <Windows.h>
#include <cstdint>
#include "MinHook.h"

#pragma comment(lib, "user32.lib")

namespace
{
    // Window Spy Client coordinates for Split View button
    constexpr int SPLIT_VIEW_X = -1149;
    constexpr int SPLIT_VIEW_Y = 632;

    // MATCH_SCREEN constructor @ 0x006DC3C0 (__thiscall)
    typedef void* (__thiscall* MatchScreenCtor_t)(void* thisPtr, int matchCtx);
    MatchScreenCtor_t fpMatchScreenCtor = nullptr;

    BOOL CALLBACK FindGameWindowProc(HWND hwnd, LPARAM lParam)
    {
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid == GetCurrentProcessId() && IsWindowVisible(hwnd))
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

    DWORD WINAPI DelayedClickThread(LPVOID /*lpParam*/)
    {
        // Wait for the match screen and bottom bar to render
        Sleep(1000);

        HWND hwnd = GetFMWindow();
        if (hwnd != nullptr)
        {
            POINT origPos{};
            GetCursorPos(&origPos);

            POINT targetPos{ SPLIT_VIEW_X, SPLIT_VIEW_Y };
            ClientToScreen(hwnd, &targetPos);

            SetCursorPos(targetPos.x, targetPos.y);
            Sleep(50);

            mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
            Sleep(40);
            mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
            Sleep(30);

            SetCursorPos(origPos.x, origPos.y);
        }
        return 0;
    }

    void* __fastcall Hooked_MatchScreenCtor(void* thisPtr, void* /*edx*/, int matchCtx)
    {
        void* result = fpMatchScreenCtor(thisPtr, matchCtx);

        HANDLE hThread = CreateThread(nullptr, 0, DelayedClickThread, nullptr, 0, nullptr);
        if (hThread != nullptr)
        {
            CloseHandle(hThread);
        }

        return result;
    }
}

void InitMatchHelperHooks()
{
    LPVOID pTarget = reinterpret_cast<LPVOID>(0x006DC3C0);
    if (MH_CreateHook(pTarget, &Hooked_MatchScreenCtor, reinterpret_cast<LPVOID*>(&fpMatchScreenCtor)) == MH_OK)
    {
        MH_EnableHook(pTarget);
    }
}
