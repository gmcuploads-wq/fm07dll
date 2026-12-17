#include "match_helper.h"
#include <Windows.h>
#include <cstdint>
#include <cstdio>
#include "MinHook.h"

#pragma comment(lib, "user32.lib")

namespace
{
    // Screen coordinates from Window Spy ("Screen: 771, 632")
    constexpr int SPLIT_VIEW_SCREEN_X = 771;
    constexpr int SPLIT_VIEW_SCREEN_Y = 632;

    typedef void* (__thiscall* MatchScreenCtor_t)(void* thisPtr, int matchCtx);
    MatchScreenCtor_t fpMatchScreenCtor = nullptr;

    void WriteMatchLog(const char* msg)
    {
        FILE* f = nullptr;
        if (fopen_s(&f, "fm07_match.log", "a") == 0 && f != nullptr)
        {
            fprintf(f, "%s\n", msg);
            fclose(f);
        }
    }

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
        Sleep(1000);

        HWND hwnd = GetFMWindow();
        char buf[128]{};
        sprintf_s(buf, "DelayedClickThread: hwnd=0x%p, fg=0x%p", hwnd, GetForegroundWindow());
        WriteMatchLog(buf);

        if (hwnd != nullptr)
        {
            POINT origPos{};
            GetCursorPos(&origPos);

            SetCursorPos(SPLIT_VIEW_SCREEN_X, SPLIT_VIEW_SCREEN_Y);
            Sleep(60);

            mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
            Sleep(50);
            mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
            Sleep(40);

            SetCursorPos(origPos.x, origPos.y);
            WriteMatchLog("Clicked (771, 632) and restored cursor.");
        }
        return 0;
    }

    void* __fastcall Hooked_MatchScreenCtor(void* thisPtr, void* /*edx*/, int matchCtx)
    {
        WriteMatchLog("Hooked_MatchScreenCtor fired!");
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
    MH_STATUS stCreate = MH_CreateHook(pTarget, &Hooked_MatchScreenCtor, reinterpret_cast<LPVOID*>(&fpMatchScreenCtor));
    MH_STATUS stEnable = (stCreate == MH_OK) ? MH_EnableHook(pTarget) : stCreate;

    char buf[128]{};
    sprintf_s(buf, "InitMatchHelperHooks: create=%d, enable=%d", (int)stCreate, (int)stEnable);
    WriteMatchLog(buf);
}

