#include "match_helper.h"
#include <Windows.h>
#include <cstdint>
#include "MinHook.h"

namespace
{
    // MATCH_SCREEN::UpdateMatchPhase @ 0x006DF4C0 (__thiscall)
    typedef void(__thiscall* UpdateMatchPhase_t)(void* thisPtr, char forceUpdate);
    UpdateMatchPhase_t fpUpdateMatchPhase = nullptr;

    uintptr_t g_LastConfiguredMatchObj = 0;

    void __fastcall Hooked_UpdateMatchPhase(void* thisPtr, void* /*edx*/, char forceUpdate)
    {
        if (thisPtr != nullptr)
        {
            // thisPtr + 0x1260 holds the active match UI controller object
            uintptr_t matchObj = *reinterpret_cast<uintptr_t*>(
                reinterpret_cast<uintptr_t>(thisPtr) + 0x1260);

            if (matchObj != 0 && matchObj != g_LastConfiguredMatchObj)
            {
                // +0x268D: 0 = Overview ('bmin'), 1 = Split View ('mpdl')
                // Setting this to 1 before FUN_006DF4C0 runs makes kickoff natively open Split View
                uint8_t* pViewMode = reinterpret_cast<uint8_t*>(matchObj + 0x268D);
                if (*pViewMode == 0 || *pViewMode == 3)
                {
                    *pViewMode = 1;
                }
                g_LastConfiguredMatchObj = matchObj;
            }
        }

        fpUpdateMatchPhase(thisPtr, forceUpdate);
    }
}

void InitMatchHelperHooks()
{
    LPVOID pTarget = reinterpret_cast<LPVOID>(0x006DF4C0);
    if (MH_CreateHook(pTarget, &Hooked_UpdateMatchPhase, reinterpret_cast<LPVOID*>(&fpUpdateMatchPhase)) == MH_OK)
    {
        MH_EnableHook(pTarget);
    }
}

