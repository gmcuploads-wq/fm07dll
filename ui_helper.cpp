#include "ui_helper.h"
#include "config.h"
#include "MinHook.h"
#include <windows.h>
#include <cstdint>
#include <cstring>

namespace {

constexpr uintptr_t ADDR_PLAYER_GET_PROPERTY = 0x009C5BF0; // __thiscall, 2 stack args (RET 8)
constexpr uintptr_t ADDR_STR_HEIGHT_CM       = 0x012BDBBC; // "<%number#1> cm[COMMENT..."
constexpr uintptr_t ADDR_STR_WEIGHT_KG       = 0x012C3FE4; // "<%number#1> kg[COMMENT..."

using PlayerGetProperty_t = bool(__thiscall*)(int* playerPropObj, uint32_t fourCC, void* outVariant);
PlayerGetProperty_t Original_PlayerGetProperty = nullptr;

void StripHeightAndWeightUnitStrings() {
    auto patchString = [](uintptr_t addr, const char* replacement) {
        size_t len = std::strlen(replacement) + 1;
        DWORD oldProtect = 0;
        if (VirtualProtect(reinterpret_cast<LPVOID>(addr), len, PAGE_READWRITE, &oldProtect)) {
            std::memcpy(reinterpret_cast<void*>(addr), replacement, len);
            VirtualProtect(reinterpret_cast<LPVOID>(addr), len, oldProtect, &oldProtect);
        }
    };

    patchString(ADDR_STR_HEIGHT_CM, "<%number#1>[COMMENT - height of a player in centimetres]");
    patchString(ADDR_STR_WEIGHT_KG, "<%number#1>[COMMENT - weight of a player in kgs]");
}

bool __fastcall Hooked_PlayerGetProperty(int* playerPropObj, void* /*edx*/, uint32_t fourCC, void* outVariant) {
    bool ok = Original_PlayerGetProperty(playerPropObj, fourCC, outVariant);

    if (ok && fourCC == 0x50686569 && playerPropObj && outVariant) {
        // playerPropObj - 1 is PERSON*; vtable[0x14 / 4](fourCC) returns ACTUAL_PLAYER*
        int* personObj = playerPropObj - 1;
        uintptr_t vtable = static_cast<uintptr_t>(static_cast<uint32_t>(*personObj));
        if (vtable > 0x00400000 && vtable < 0x01600000) {
            using GetChildPropObj_t = uintptr_t(__thiscall*)(void*, uint32_t);
            GetChildPropObj_t getChild = reinterpret_cast<GetChildPropObj_t>(*reinterpret_cast<uintptr_t*>(vtable + 0x14));
            uintptr_t actualPlayer = getChild(personObj, fourCC);
            if (actualPlayer > 0x00400000) {
                int16_t ca = *reinterpret_cast<int16_t*>(actualPlayer + 0x14);
                if (ca > 0 && ca <= 200) {
                    *reinterpret_cast<int32_t*>(reinterpret_cast<uintptr_t>(outVariant) + 4) = static_cast<int32_t>(ca);
                }
            }
        }
    }

    return ok;
}

} // namespace

void InitUIHelperHooks() {
    if (!g_Config.ShowCAAndPAInProfile) {
        return;
    }

    StripHeightAndWeightUnitStrings();
    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_PLAYER_GET_PROPERTY),
        reinterpret_cast<LPVOID>(&Hooked_PlayerGetProperty),
        reinterpret_cast<LPVOID*>(&Original_PlayerGetProperty)
    );
}

void RemoveUIHelperHooks() {
    if (Original_PlayerGetProperty) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_PLAYER_GET_PROPERTY));
        Original_PlayerGetProperty = nullptr;
    }
}
