#include "match_helper.h"
#include <Windows.h>
#include <atomic>
#include <cstdint>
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

    // Human MATCH_SCREEN constructor @ 0x006E10B0 (__thiscall, 4 stack args)
    typedef void* (__thiscall* HumanMatchScreenCtor_t)(
        void* thisPtr, uint32_t param2, uint8_t param3, uint8_t param4, int param5);
    HumanMatchScreenCtor_t fpHumanMatchScreenCtor = nullptr;

    // GetCursorPos hook to spoof mouse location without moving the real cursor
    typedef BOOL(WINAPI* GetCursorPos_t)(LPPOINT lpPoint);
    GetCursorPos_t fpGetCursorPos = nullptr;

    std::atomic<bool>  g_SpoofCursor{ false };
    std::atomic<POINT> g_SpoofedPoint{ POINT{0, 0} };

    std::atomic<uint32_t> g_LastTriggeredMatchDate{ 0xFFFFFFFF };

    BOOL WINAPI Hooked_GetCursorPos(LPPOINT lpPoint)
    {
        if (g_SpoofCursor.load() && lpPoint != nullptr)
        {
            *lpPoint = g_SpoofedPoint.load();
            return TRUE;
        }
        return fpGetCursorPos(lpPoint);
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
        POINT screenPt{ clientX, clientY };
        ClientToScreen(hwnd, &screenPt);

        g_SpoofedPoint.store(screenPt);
        g_SpoofCursor.store(true);

        LPARAM lParam = MAKELPARAM(clientX, clientY);
        PostMessageA(hwnd, WM_MOUSEMOVE, 0, lParam);
        Sleep(20);
        PostMessageA(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lParam);
        Sleep(40);
        PostMessageA(hwnd, WM_LBUTTONUP, 0, lParam);
        Sleep(20);

        g_SpoofCursor.store(false);
    }

    DWORD WINAPI DelayedVirtualClickThread(LPVOID /*lpParam*/)
    {
        // Wait for match screen to finish initial render
        Sleep(1200);

        HWND hwnd = GetFMWindow();
        if (hwnd != nullptr)
        {
            // Step 1: Switch to Split View once
            VirtualClickClient(hwnd, RATINGS_CLIENT_X, RATINGS_CLIENT_Y);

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
    if (MH_CreateHookApi(L"user32", "GetCursorPos", &Hooked_GetCursorPos, reinterpret_cast<LPVOID*>(&fpGetCursorPos)) == MH_OK)
    {
        MH_EnableHook(MH_ALL_HOOKS);
    }

    LPVOID pTarget = reinterpret_cast<LPVOID>(0x006E10B0);
    if (MH_CreateHook(pTarget, &Hooked_HumanMatchScreenCtor, reinterpret_cast<LPVOID*>(&fpHumanMatchScreenCtor)) == MH_OK)
    {
        MH_EnableHook(pTarget);
    }
}
