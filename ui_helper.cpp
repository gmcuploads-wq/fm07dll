#include "ui_helper.h"
#include "config.h"
#include "MinHook.h"
#include <windows.h>
#include <cstdint>
#include <cstring>

namespace {

constexpr uintptr_t ADDR_PERSON_GET_PROP   = 0x009C5BF0; // __thiscall, 2 stack args (RET 8) — called by both Squad View & Personal Screen
constexpr uintptr_t ADDR_VARIANT_SET_INT16 = 0x00DF43B0; // __thiscall, 1 stack arg (RET 4)
constexpr uintptr_t ADDR_VARIANT_ASSIGN    = 0x00DF1C80; // __thiscall, 1 stack arg (RET 4)
constexpr uintptr_t ADDR_VARIANT_DTOR      = 0x00DF1C70; // __thiscall, 0 stack args (RET)
constexpr uintptr_t ADDR_STR_HEIGHT_CM     = 0x012BDBBC; // "<%number#1> cm[COMMENT..."
constexpr uintptr_t ADDR_STR_WEIGHT_KG     = 0x012C3FE4; // "<%number#1> kg[COMMENT..."

using PersonGetProp_t   = bool(__thiscall*)(int* personPropObj, uint32_t fourCC, void* outVariant);
using VariantSetInt16_t = void(__thiscall*)(void* variant, int value);
using VariantAssign_t   = void(__thiscall*)(void* dstVariant, const void* srcVariant);
using VariantDtor_t     = void(__thiscall*)(void* variant);

PersonGetProp_t Original_PersonGetProp = nullptr;
const VariantSetInt16_t VariantSetInt16 = reinterpret_cast<VariantSetInt16_t>(ADDR_VARIANT_SET_INT16);
const VariantAssign_t   VariantAssign   = reinterpret_cast<VariantAssign_t>(ADDR_VARIANT_ASSIGN);
const VariantDtor_t     VariantDtor     = reinterpret_cast<VariantDtor_t>(ADDR_VARIANT_DTOR);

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

bool __fastcall Hooked_PersonGetProp(int* personPropObj, void* /*edx*/, uint32_t fourCC, void* outVariant) {
    if (fourCC == 0x50686569 && personPropObj && outVariant) {
        // personPropObj - 1 is PERSON*; vtable[0x14 / 4](fourCC) returns ACTUAL_PLAYER*
        int* personObj = personPropObj - 1;
        uintptr_t vtable = static_cast<uintptr_t>(static_cast<uint32_t>(*personObj));
        if (vtable > 0x00400000 && vtable < 0x01600000) {
            using GetChildPropObj_t = uintptr_t(__thiscall*)(void*, uint32_t);
            GetChildPropObj_t getChild = reinterpret_cast<GetChildPropObj_t>(*reinterpret_cast<uintptr_t*>(vtable + 0x14));
            uintptr_t actualPlayer = getChild(personObj, fourCC);
            if (actualPlayer > 0x00400000) {
                int16_t ca = *reinterpret_cast<int16_t*>(actualPlayer + 0x14);
                if (ca > 0 && ca <= 200) {
                    uint8_t tempVariant[16] = { 0 };
                    VariantSetInt16(tempVariant, static_cast<int>(ca));
                    VariantAssign(outVariant, tempVariant);
                    VariantDtor(tempVariant);
                    return true;
                }
            }
        }
    }

    return Original_PersonGetProp(personPropObj, fourCC, outVariant);
}

} // namespace

void InitUIHelperHooks() {
    if (!g_Config.ShowCAAndPAInProfile) {
        return;
    }

    StripHeightAndWeightUnitStrings();
    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_PERSON_GET_PROP),
        reinterpret_cast<LPVOID>(&Hooked_PersonGetProp),
        reinterpret_cast<LPVOID*>(&Original_PersonGetProp)
    );
}

void RemoveUIHelperHooks() {
    if (Original_PersonGetProp) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_PERSON_GET_PROP));
        Original_PersonGetProp = nullptr;
    }
}
