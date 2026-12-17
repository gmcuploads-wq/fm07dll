#include "match_helper.h"
#include <Windows.h>
#include <cstdint>
#include "MinHook.h"

namespace
{
    // MATCH_SCREEN::UpdateLayout @ 0x006DEEF0 (__thiscall)
    typedef void(__thiscall* UpdateMatchLayout_t)(void* thisPtr, char isMatchActive);
    UpdateMatchLayout_t fpUpdateMatchLayout = nullptr;

    void* g_LastSplitViewMatchScreen = nullptr;

    void __fastcall Hooked_UpdateMatchLayout(void* thisPtr, void* /*edx*/, char isMatchActive)
    {
        if (thisPtr != nullptr && thisPtr != g_LastSplitViewMatchScreen)
        {
            // param_1[0x498] is at byte offset 0x498 * 4 = 0x1260
            uintptr_t matchObj = *reinterpret_cast<uintptr_t*>(
                reinterpret_cast<uintptr_t>(thisPtr) + 0x1260);

            if (matchObj != 0)
            {
                // +0x268D: 0 = Single/Overview, 1 = Split View (left 'mpll' + right 'mplr')
                uint8_t* pViewMode = reinterpret_cast<uint8_t*>(matchObj + 0x268D);
                if (*pViewMode == 0)
                {
                    *pViewMode = 1;
                }
                g_LastSplitViewMatchScreen = thisPtr;
            }
        }

        fpUpdateMatchLayout(thisPtr, isMatchActive);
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
