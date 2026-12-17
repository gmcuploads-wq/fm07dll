#include "match_helper.h"
#include <Windows.h>
#include <cstdint>
#include <cstdio>
#include "MinHook.h"

#pragma comment(lib, "user32.lib")

namespace
{
    constexpr int SPLIT_VIEW_SCREEN_X = 771;
    constexpr int SPLIT_VIEW_SCREEN_Y = 632;

    void* fpHumanMatchScreenCtor = nullptr;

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
        // Wait for match screen transition and bottom bar to render
        Sleep(1200);

        HWND hwnd = GetFMWindow();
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
            WriteMatchLog("Clicked (771, 632) for Split View.");
        }
        return 0;
    }

    void __stdcall OnHumanMatchScreenEnter()
    {
        WriteMatchLog("OnHumanMatchScreenEnter (0x006E10B0) triggered!");
        HANDLE hThread = CreateThread(nullptr, 0, DelayedClickThread, nullptr, 0, nullptr);
        if (hThread != nullptr)
        {
            CloseHandle(hThread);
        }
    }

    __declspec(naked) void Hooked_HumanMatchScreenCtor()
    {
        __asm
        {
            push ecx
            push edx
            call OnHumanMatchScreenEnter
            pop edx
            pop ecx
            jmp dword ptr [fpHumanMatchScreenCtor]
        }
    }
}

void InitMatchHelperHooks()
{
    LPVOID pTarget = reinterpret_cast<LPVOID>(0x006E10B0);
    MH_STATUS stCreate = MH_CreateHook(pTarget, &Hooked_HumanMatchScreenCtor, &fpHumanMatchScreenCtor);
    MH_STATUS stEnable = (stCreate == MH_OK) ? MH_EnableHook(pTarget) : stCreate;

    char buf[128]{};
    sprintf_s(buf, "InitMatchHelperHooks (0x006E10B0): create=%d, enable=%d", (int)stCreate, (int)stEnable);
    WriteMatchLog(buf);
}

