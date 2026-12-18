#include "ui_helper.h"
#include "config.h"
#include "MinHook.h"
#include <windows.h>
#include <cstdint>
#include <cstring>

namespace {

constexpr uintptr_t ADDR_ACTUAL_PLAYER_GET_PROP  = 0x009D4BB0; // Squad View & tables (__thiscall, RET 8)
constexpr uintptr_t ADDR_SERIALIZE_PERSON_RECORD = 0x00806E70; // Profile packet serializer (__thiscall, RET 4)
constexpr uintptr_t ADDR_VARIANT_SET_INT16       = 0x00DF43B0; // __thiscall, 1 stack arg (RET 4)
constexpr uintptr_t ADDR_VARIANT_ASSIGN          = 0x00DF1C80; // __thiscall, 1 stack arg (RET 4)
constexpr uintptr_t ADDR_VARIANT_DTOR            = 0x00DF1C70; // __thiscall, 0 stack args (RET)
constexpr uintptr_t ADDR_STR_HEIGHT_CM           = 0x012BDBBC; // "<%number#1> cm[COMMENT..."
constexpr uintptr_t ADDR_STR_WEIGHT_KG           = 0x012C3FE4; // "<%number#1> kg[COMMENT..."

using GetProperty_t           = bool(__thiscall*)(int* propObj, uint32_t fourCC, void* outVariant);
using SerializePersonRecord_t = bool(__thiscall*)(void* record, void* stream);
using VariantSetInt16_t       = void(__thiscall*)(void* variant, int value);
using VariantAssign_t         = void(__thiscall*)(void* dstVariant, const void* srcVariant);
using VariantDtor_t           = void(__thiscall*)(void* variant);

GetProperty_t           Original_ActualPlayerGetProp   = nullptr;
SerializePersonRecord_t Original_SerializePersonRecord = nullptr;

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

void WriteCAIntoVariant(void* outVariant, int16_t ca) {
    uint8_t tempVariant[16] = { 0 };
    VariantSetInt16(tempVariant, static_cast<int>(ca));
    VariantAssign(outVariant, tempVariant);
    VariantDtor(tempVariant);
}

// 1. Squad View & Search Tables (0x009D4BB0)
bool __fastcall Hooked_ActualPlayerGetProp(int* propObj, void* /*edx*/, uint32_t fourCC, void* outVariant) {
    if (fourCC == 0x50686569 && propObj && outVariant) {
        uintptr_t actualPlayer = reinterpret_cast<uintptr_t>(propObj) - 0x10;
        uintptr_t vtable = *reinterpret_cast<uintptr_t*>(actualPlayer);
        if (vtable > 0x00400000 && vtable < 0x01600000) {
            int16_t ca = *reinterpret_cast<int16_t*>(actualPlayer + 0x14);
            if (ca > 0 && ca <= 200) {
                WriteCAIntoVariant(outVariant, ca);
                return true;
            }
        }
    }

    return Original_ActualPlayerGetProp(propObj, fourCC, outVariant);
}

// 2. Player Personal / Profile Packet Serializer (0x00806E70)
//    PERSON_RECORD + 0x100 holds CA; + 0x102 holds Height (serialized into panel + 0x1436)
bool __fastcall Hooked_SerializePersonRecord(void* record, void* /*edx*/, void* stream) {
    if (!record) {
        return Original_SerializePersonRecord(record, stream);
    }

    uintptr_t recAddr = reinterpret_cast<uintptr_t>(record);
    int16_t ca = *reinterpret_cast<int16_t*>(recAddr + 0x100);
    int16_t* heightPtr = reinterpret_cast<int16_t*>(recAddr + 0x102);
    int16_t origHeight = *heightPtr;

    bool swapped = (ca > 0 && ca <= 200 && origHeight >= 120 && origHeight <= 230);
    if (swapped) {
        *heightPtr = ca;
    }

    bool ok = Original_SerializePersonRecord(record, stream);

    if (swapped) {
        *heightPtr = origHeight;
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
        reinterpret_cast<LPVOID>(ADDR_ACTUAL_PLAYER_GET_PROP),
        reinterpret_cast<LPVOID>(&Hooked_ActualPlayerGetProp),
        reinterpret_cast<LPVOID*>(&Original_ActualPlayerGetProp)
    );
    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_SERIALIZE_PERSON_RECORD),
        reinterpret_cast<LPVOID>(&Hooked_SerializePersonRecord),
        reinterpret_cast<LPVOID*>(&Original_SerializePersonRecord)
    );
}

void RemoveUIHelperHooks() {
    if (Original_ActualPlayerGetProp) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_ACTUAL_PLAYER_GET_PROP));
        Original_ActualPlayerGetProp = nullptr;
    }
    if (Original_SerializePersonRecord) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_SERIALIZE_PERSON_RECORD));
        Original_SerializePersonRecord = nullptr;
    }
}
