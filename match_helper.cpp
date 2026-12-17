#include "match_helper.h"
#include <Windows.h>
#include <cstdint>
#include <cstdio>
#include "MinHook.h"

namespace
{
    constexpr uint32_t MSG_INIT       = 0x696E6974; // 'init'
    constexpr uint32_t MSG_SHOWN      = 0x7368776E; // 'shwn'
    constexpr uint32_t MSG_SPLIT_VIEW = 0x736C7076; // 'slpv'

    typedef uint8_t(__thiscall* MatchScreenReceiveMsg_t)(void* thisPtr, uint32_t msgId, void* msgData);
    MatchScreenReceiveMsg_t fpMatchScreenReceiveMsg = nullptr;

    void* g_LastSplitViewScreen = nullptr;

    uint8_t __fastcall Hooked_MatchScreenReceiveMsg(void* thisPtr, void* /*edx*/, uint32_t msgId, void* msgData)
    {
        if (thisPtr != nullptr && msgId == MSG_INIT)
        {
            // Reset one-shot tracker for each new Match Screen instance
            g_LastSplitViewScreen = nullptr;
        }

        uint8_t result = fpMatchScreenReceiveMsg(thisPtr, msgId, msgData);

        // Trigger 'slpv' once when the screen is actually shown ('shwn')
        if (thisPtr != nullptr && msgId == MSG_SHOWN && thisPtr != g_LastSplitViewScreen)
        {
            g_LastSplitViewScreen = thisPtr;
            fpMatchScreenReceiveMsg(thisPtr, MSG_SPLIT_VIEW, msgData);
        }

        return result;
    }
}

void InitMatchHelperHooks()
{
    LPVOID pTarget = reinterpret_cast<LPVOID>(0x006E0330);
    if (MH_CreateHook(pTarget, &Hooked_MatchScreenReceiveMsg, reinterpret_cast<LPVOID*>(&fpMatchScreenReceiveMsg)) == MH_OK)
    {
        MH_EnableHook(pTarget);
    }
}
