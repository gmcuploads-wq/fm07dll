#include "match_helper.h"
#include <Windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include "MinHook.h"

#pragma comment(lib, "user32.lib")

namespace
{
    // Default client coordinates (press F10 on Split View / F11 on Play in-game to log exact values)
    int g_SplitViewClientX = 417;
    int g_SplitViewClientY = 372;

    int g_PlayButtonClientX = 462;
    int g_PlayButtonClientY = 559;

    // FM 2007 calendar globals (from verified memory map)
    constexpr uintptr_t ADDR_DAY_OF_YEAR  = 0x0183FFD8; // int16_t
    constexpr uintptr_t ADDR_CURRENT_YEAR = 0x0183FFDA; // int16_t

    // Human MATCH_SCREEN constructor @ 0x006E10B0 (__thiscall, 4 stack args)
    typedef void* (__thiscall* HumanMatchScreenCtor_t)(
        void* thisPtr, uint32_t param2, uint8_t param3, uint8_t param4, int param5);
    HumanMatchScreenCtor_t fpHumanMatchScreenCtor = nullptr;

    std::atomic<uint32_t> g_LastTriggeredMatchDate{ 0xFFFFFFFF };

    void WriteMatchLog(const char* msg)
    {
        FILE* f = nullptr;
        if (fopen_s(&f, "fm07_match.log", "a") == 0 && f != nullptr)
        {
            fprintf(f, "%s\n", msg);
            fclose(f);
        }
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

    void VirtualClickClient(HWND hwnd, int clientX, int clientY)
    {
        LPARAM lParam = MAKELPARAM(clientX, clientY);
        PostMessageA(hwnd, WM_MOUSEMOVE, 0, lParam);
        PostMessageA(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lParam);
        Sleep(40);
        PostMessageA(hwnd, WM_LBUTTONUP, 0, lParam);
    }

    // Background hotkey listener: F10 records Split View client coords, F11 records Play client coords
    DWORD WINAPI CalibrationHotkeyThread(LPVOID /*lpParam*/)
    {
        while (true)
        {
            Sleep(50);
            HWND hwnd = GetFMWindow();
            if (hwnd == nullptr || GetForegroundWindow() != hwnd)
                continue;

            if (GetAsyncKeyState(VK_F10) & 1)
            {
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(hwnd, &pt);
                g_SplitViewClientX = pt.x;
                g_SplitViewClientY = pt.y;

                char buf[128]{};
                sprintf_s(buf, "CALIBRATED Split View Client Coords: X=%ld, Y=%ld", pt.x, pt.y);
                WriteMatchLog(buf);
                MessageBeep(MB_OK);
            }

            if (GetAsyncKeyState(VK_F11) & 1)
            {
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(hwnd, &pt);
                g_PlayButtonClientX = pt.x;
                g_PlayButtonClientY = pt.y;

                char buf[128]{};
                sprintf_s(buf, "CALIBRATED Play Button Client Coords: X=%ld, Y=%ld", pt.x, pt.y);
                WriteMatchLog(buf);
                MessageBeep(MB_OK);
            }
        }
        return 0;
    }

    DWORD WINAPI DelayedVirtualClickThread(LPVOID /*lpParam*/)
    {
        Sleep(1200);

        HWND hwnd = GetFMWindow();
        if (hwnd != nullptr)
        {
            VirtualClickClient(hwnd, g_SplitViewClientX, g_SplitViewClientY);
            Sleep(350);
            VirtualClickClient(hwnd, g_PlayButtonClientX, g_PlayButtonClientY);
        }

        return 0;
    }

    void* __fastcall Hooked_HumanMatchScreenCtor(
        void* thisPtr, void* /*edx*/, uint32_t param2, uint8_t param3, uint8_t param4, int param5)
    {
        void* result = fpHumanMatchScreenCtor(thisPtr, param2, param3, param4, param5);

        uint32_t todayKey = GetCurrentMatchDateKey();
        uint32_t prevKey  = g_LastTriggeredMatchDate.exchange(todayKey);

        // Strictly trigger ONCE per match day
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

    HANDLE hCalThread = CreateThread(nullptr, 0, CalibrationHotkeyThread, nullptr, 0, nullptr);
    if (hCalThread != nullptr)
    {
        CloseHandle(hCalThread);
    }
}
