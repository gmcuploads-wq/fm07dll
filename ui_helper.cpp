#include "ui_helper.h"
#include "config.h"
#include "MinHook.h"
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace {

constexpr uintptr_t ADDR_ACTUAL_PLAYER_GET_PROP = 0x009D4BB0; // Squad View & tables (__thiscall, RET 8)
constexpr uintptr_t ADDR_PROFILE_DESERIALIZE    = 0x00546760; // Profile packet reader (__thiscall, RET 4)
constexpr uintptr_t ADDR_PERSONAL_PANEL_BUILD   = 0x00540B60; // Profile panel renderer (__fastcall, 0 stack args)
constexpr uintptr_t ADDR_VARIANT_SET_INT16      = 0x00DF43B0; // __thiscall, 1 stack arg (RET 4)
constexpr uintptr_t ADDR_VARIANT_ASSIGN         = 0x00DF1C80; // __thiscall, 1 stack arg (RET 4)
constexpr uintptr_t ADDR_VARIANT_DTOR           = 0x00DF1C70; // __thiscall, 0 stack args (RET)
constexpr uintptr_t ADDR_STR_HEIGHT_CM          = 0x012BDBBC; // "<%number#1> cm[COMMENT..."
constexpr uintptr_t ADDR_STR_WEIGHT_KG          = 0x012C3FE4; // "<%number#1> kg[COMMENT..."

using GetProperty_t        = bool(__thiscall*)(int* propObj, uint32_t fourCC, void* outVariant);
using DeserializeProfile_t = void(__thiscall*)(void* panel, int msg);
using BuildPersonalPanel_t = void(__fastcall*)(uintptr_t panel, void* edx);
using VariantSetInt16_t    = void(__thiscall*)(void* variant, int value);
using VariantAssign_t      = void(__thiscall*)(void* dstVariant, const void* srcVariant);
using VariantDtor_t        = void(__thiscall*)(void* variant);

GetProperty_t        Original_ActualPlayerGetProp = nullptr;
DeserializeProfile_t Original_DeserializeProfile  = nullptr;
BuildPersonalPanel_t Original_BuildPersonalPanel  = nullptr;

const VariantSetInt16_t VariantSetInt16 = reinterpret_cast<VariantSetInt16_t>(ADDR_VARIANT_SET_INT16);
const VariantAssign_t   VariantAssign   = reinterpret_cast<VariantAssign_t>(ADDR_VARIANT_ASSIGN);
const VariantDtor_t     VariantDtor     = reinterpret_cast<VariantDtor_t>(ADDR_VARIANT_DTOR);

void LogUIDebug(const char* tag, uintptr_t panel, int16_t ca, int16_t h, int16_t pa) {
    if (!g_Config.DebugLogging) return;
    char exePath[MAX_PATH] = { 0 };
    GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    std::string dir(exePath);
    size_t pos = dir.find_last_of("\\/");
    if (pos != std::string::npos) dir = dir.substr(0, pos + 1);
    std::string logPath = dir + "fm07_ui_debug.log";

    FILE* f = nullptr;
    if (fopen_s(&f, logPath.c_str(), "a") == 0 && f) {
        fprintf(f, "[%s] panel=0x%08X | +0x142C(CA)=%d | +0x1436(H)=%d | +0x1438(PA)=%d\n",
            tag, static_cast<uint32_t>(panel), static_cast<int>(ca), static_cast<int>(h), static_cast<int>(pa));
        fclose(f);
    }
}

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

// 2. Profile Packet Reader (0x00546760)
void __fastcall Hooked_DeserializeProfile(void* panel, void* /*edx*/, int msg) {
    Original_DeserializeProfile(panel, msg);
    if (!panel) return;

    uintptr_t p = reinterpret_cast<uintptr_t>(panel);
    int16_t ca = *reinterpret_cast<int16_t*>(p + 0x142C);
    int16_t h  = *reinterpret_cast<int16_t*>(p + 0x1436);
    int16_t pa = *reinterpret_cast<int16_t*>(p + 0x1438);
    LogUIDebug("0x00546760", p, ca, h, pa);

    if (ca > 0 && ca <= 200) {
        *reinterpret_cast<int16_t*>(p + 0x1436) = ca;
    }
}

// 3. Profile Panel Renderer (0x00540B60 -> reads [edi + 0x1436] at 0x005412B1)
void __fastcall Hooked_BuildPersonalPanel(uintptr_t panel, void* edx) {
    if (panel) {
        if (g_Config.DebugLogging) {
            char exePath[MAX_PATH] = { 0 };
            GetModuleFileNameA(nullptr, exePath, MAX_PATH);
            std::string dir(exePath);
            size_t pos = dir.find_last_of("\\/");
            if (pos != std::string::npos) dir = dir.substr(0, pos + 1);
            FILE* f = nullptr;
            if (fopen_s(&f, (dir + "fm07_ui_debug.log").c_str(), "a") == 0 && f) {
                fprintf(f, "[0x00540B60] panel=0x%08X | H(+0x1436)=%d | PA(+0x1438)=%d | candidates(1..200): ",
                    static_cast<uint32_t>(panel),
                    static_cast<int>(*reinterpret_cast<int16_t*>(panel + 0x1436)),
                    static_cast<int>(*reinterpret_cast<int16_t*>(panel + 0x1438)));
                for (uintptr_t off = 0x1260; off <= 0x1460; off += 2) {
                    int16_t v = *reinterpret_cast<int16_t*>(panel + off);
                    if (v >= 20 && v <= 200) {
                        fprintf(f, "+0x%04X=%d ", static_cast<uint32_t>(off), static_cast<int>(v));
                    }
                }
                fprintf(f, "\n");
                fclose(f);
            }
        }
    }

    Original_BuildPersonalPanel(panel, edx);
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
        reinterpret_cast<LPVOID>(ADDR_PROFILE_DESERIALIZE),
        reinterpret_cast<LPVOID>(&Hooked_DeserializeProfile),
        reinterpret_cast<LPVOID*>(&Original_DeserializeProfile)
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
    if (Original_DeserializeProfile) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_PROFILE_DESERIALIZE));
        Original_DeserializeProfile = nullptr;
    }
    if (Original_BuildPersonalPanel) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_PERSONAL_PANEL_BUILD));
        Original_BuildPersonalPanel = nullptr;
    }
}
