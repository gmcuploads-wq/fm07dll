#include "match_helper.h"
#include <Windows.h>
#include <cstdint>
#include "MinHook.h"

namespace
{
    // FourCC message constants in MATCH_SCREEN::receive_message (0x006E0330)
    constexpr uint32_t MSG_INIT       = 0x696E6974; // 'init'
    constexpr uint32_t MSG_SPLIT_VIEW = 0x736C7076; // 'slpv'

    typedef uint8_t(__thiscall* MatchScreenReceiveMsg_t)(void* thisPtr, uint32_t msgId, void* msgData);
    MatchScreenReceiveMsg_t fpMatchScreenReceiveMsg = nullptr;

    uint8_t __fastcall Hooked_MatchScreenReceiveMsg(void* thisPtr, void* /*edx*/, uint32_t msgId, void* msgData)
    {
        uint8_t result = fpMatchScreenReceiveMsg(thisPtr, msgId, msgData);

        // Immediately after Match Screen finishes 'init', trigger the native 'slpv' (Split View) action
        if (thisPtr != nullptr && msgId == MSG_INIT)
        {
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
