#include "ui_helper.h"
#include "config.h"
#include "MinHook.h"
#include <windows.h>
#include <cstdint>
#include <cstring>

namespace {

constexpr uintptr_t ADDR_ACTUAL_PLAYER_GET_PROP = 0x009D4BB0; // Squad View & tables (__thiscall, RET 8)
constexpr uintptr_t ADDR_PERSONAL_PANEL_BUILD   = 0x00540B60; // Player Personal / Profile Screen (__fastcall, 0 stack args)
constexpr uintptr_t ADDR_GET_PERSON_BY_UID      = 0x00B63220; // __thiscall(void* g_Database, int personUid) -> PERSON*
constexpr uintptr_t ADDR_GLOBAL_DATABASE        = 0x0183FE98; // void* g_Database
constexpr uintptr_t ADDR_VARIANT_SET_INT16      = 0x00DF43B0; // __thiscall, 1 stack arg (RET 4)
constexpr uintptr_t ADDR_VARIANT_ASSIGN         = 0x00DF1C80; // __thiscall, 1 stack arg (RET 4)
constexpr uintptr_t ADDR_VARIANT_DTOR           = 0x00DF1C70; // __thiscall, 0 stack args (RET)
constexpr uintptr_t ADDR_STR_HEIGHT_CM          = 0x012BDBBC; // "<%number#1> cm[COMMENT..."
constexpr uintptr_t ADDR_STR_WEIGHT_KG          = 0x012C3FE4; // "<%number#1> kg[COMMENT..."

using GetProperty_t        = bool(__thiscall*)(int* propObj, uint32_t fourCC, void* outVariant);
using BuildPersonalPanel_t = void(__fastcall*)(uintptr_t panel);
using GetPersonByUid_t     = uintptr_t(__thiscall*)(void* database, int personUid);
using VariantSetInt16_t    = void(__thiscall*)(void* variant, int value);
using VariantAssign_t      = void(__thiscall*)(void* dstVariant, const void* srcVariant);
using VariantDtor_t        = void(__thiscall*)(void* variant);

GetProperty_t        Original_ActualPlayerGetProp = nullptr;
BuildPersonalPanel_t Original_BuildPersonalPanel  = nullptr;

const GetPersonByUid_t  GetPersonByUid  = reinterpret_cast<GetPersonByUid_t>(ADDR_GET_PERSON_BY_UID);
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

// 2. Player Personal / Profile Screen (0x00540B60)
//    panel + 0x129C holds personUid; panel + 0x1436 holds Height (replaced with CA)
void __fastcall Hooked_BuildPersonalPanel(uintptr_t panel) {
    if (panel && *reinterpret_cast<uint8_t*>(panel + 0x1364) != 0) {
        int personUid = *reinterpret_cast<int*>(panel + 0x129C);
        void* db = *reinterpret_cast<void**>(ADDR_GLOBAL_DATABASE);
        if (db && personUid != -1 && personUid != 0) {
            uintptr_t personPtr = GetPersonByUid(db, personUid);
            if (personPtr > 0x00400000) {
                uintptr_t personVtable = *reinterpret_cast<uintptr_t*>(personPtr);
                if (personVtable > 0x00400000 && personVtable < 0x01600000) {
                    using GetChildObj_t = uintptr_t(__thiscall*)(void*, uint32_t);
                    GetChildObj_t getChild = reinterpret_cast<GetChildObj_t>(*reinterpret_cast<uintptr_t*>(personVtable + 0x14));
                    uintptr_t actualPlayer = getChild(reinterpret_cast<void*>(personPtr), 0x50686569);
                    if (actualPlayer > 0x00400000) {
                        int16_t ca = *reinterpret_cast<int16_t*>(actualPlayer + 0x14);
                        if (ca > 0 && ca <= 200) {
                            *reinterpret_cast<int16_t*>(panel + 0x1436) = ca;
                        }
                    }
                }
            }
        }
    }

    Original_BuildPersonalPanel(panel);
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
        reinterpret_cast<LPVOID>(ADDR_PERSONAL_PANEL_BUILD),
        reinterpret_cast<LPVOID>(&Hooked_BuildPersonalPanel),
        reinterpret_cast<LPVOID*>(&Original_BuildPersonalPanel)
    );
}

void RemoveUIHelperHooks() {
    if (Original_ActualPlayerGetProp) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_ACTUAL_PLAYER_GET_PROP));
        Original_ActualPlayerGetProp = nullptr;
    }
    if (Original_BuildPersonalPanel) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_PERSONAL_PANEL_BUILD));
        Original_BuildPersonalPanel = nullptr;
    }
}
