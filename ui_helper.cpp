#include "ui_helper.h"
#include "config.h"
#include "MinHook.h"
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdarg>
#include <cstring>

namespace {

constexpr uintptr_t ADDR_ACTUAL_PLAYER_GET_PROP = 0x009D4BB0; // Squad View & tables (__thiscall, RET 8)
constexpr uintptr_t ADDR_SERIALIZE_HEIGHT_CALL  = 0x0053C861; // CALL dword ptr [EAX+0x1E4] (6 bytes) inside FUN_0053c540
constexpr uintptr_t ADDR_VARIANT_SET_INT16      = 0x00DF43B0; // __thiscall, 1 stack arg (RET 4)
constexpr uintptr_t ADDR_VARIANT_ASSIGN         = 0x00DF1C80; // __thiscall, 1 stack arg (RET 4)
constexpr uintptr_t ADDR_VARIANT_DTOR           = 0x00DF1C70; // __thiscall, 0 stack args (RET)
constexpr uintptr_t ADDR_STR_HEIGHT_CM          = 0x012BDBBC; // "<%number#1> cm[COMMENT..."
constexpr uintptr_t ADDR_STR_WEIGHT_KG          = 0x012C3FE4; // "<%number#1> kg[COMMENT..."

constexpr const char* ORIG_STR_HEIGHT_CM  = "<%number#1> cm[COMMENT - height of a player in centimetres]";
constexpr const char* PATCH_STR_HEIGHT_CM = "<%number#1>[COMMENT - height of a player in centimetres]";
constexpr const char* ORIG_STR_WEIGHT_KG  = "<%number#1> kg[COMMENT - weight of a player in kgs]";
constexpr const char* PATCH_STR_WEIGHT_KG = "<%number#1>[COMMENT - weight of a player in kgs]";

using GetProperty_t     = bool(__thiscall*)(int* propObj, uint32_t fourCC, void* outVariant);
using VariantSetInt16_t = void(__thiscall*)(void* variant, int value);
using VariantAssign_t   = void(__thiscall*)(void* dstVariant, const void* srcVariant);
using VariantDtor_t     = void(__thiscall*)(void* variant);

GetProperty_t Original_ActualPlayerGetProp = nullptr;

const VariantSetInt16_t VariantSetInt16 = reinterpret_cast<VariantSetInt16_t>(ADDR_VARIANT_SET_INT16);
const VariantAssign_t   VariantAssign   = reinterpret_cast<VariantAssign_t>(ADDR_VARIANT_ASSIGN);
const VariantDtor_t     VariantDtor     = reinterpret_cast<VariantDtor_t>(ADDR_VARIANT_DTOR);

bool    s_PatchedHeightStr      = false;
bool    s_PatchedWeightStr      = false;
bool    s_PatchedSerializeCall  = false;
uint8_t s_OrigSerializeBytes[6] = { 0xFF, 0x90, 0xE4, 0x01, 0x00, 0x00 };
int     s_SerLogCount           = 0;

void LogSerDebug(const char* fmt, ...) {
    if (s_SerLogCount >= 15) return;
    FILE* f = nullptr;
    if (fopen_s(&f, "fm07_ui_debug.log", "a") == 0 && f) {
        va_list args;
        va_start(args, fmt);
        std::vfprintf(f, fmt, args);
        va_end(args);
        std::fprintf(f, "\n");
        std::fclose(f);
        ++s_SerLogCount;
    }
}

bool IsReadablePtr(const void* ptr, size_t size) {
    uintptr_t addr = reinterpret_cast<uintptr_t>(ptr);
    if (addr < 0x10000 || addr > 0x7FFEFFFF || size == 0 || addr > UINTPTR_MAX - size) {
        return false;
    }

    uintptr_t cur = addr;
    uintptr_t end = addr + size;
    while (cur < end) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(reinterpret_cast<const void*>(cur), &mbi, sizeof(mbi)) == 0) return false;
        if (mbi.State != MEM_COMMIT) return false;

        DWORD prot = mbi.Protect & 0xFF;
        bool readable = (prot == PAGE_READONLY || prot == PAGE_READWRITE ||
                         prot == PAGE_WRITECOPY || prot == PAGE_EXECUTE_READ ||
                         prot == PAGE_EXECUTE_READWRITE || prot == PAGE_EXECUTE_WRITECOPY);
        if (!readable) return false;

        uintptr_t regionEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (regionEnd <= cur) return false;
        cur = regionEnd;
    }
    return true;
}

bool PatchStringChecked(uintptr_t addr, const char* expectedPrefix, const char* replacement) {
    size_t expectedLen = std::strlen(expectedPrefix);
    size_t replaceLen  = std::strlen(replacement) + 1;
    if (!IsReadablePtr(reinterpret_cast<const void*>(addr), expectedLen)) return false;
    if (std::memcmp(reinterpret_cast<const void*>(addr), expectedPrefix, expectedLen) != 0) return false;

    DWORD oldProtect = 0;
    if (VirtualProtect(reinterpret_cast<LPVOID>(addr), replaceLen, PAGE_READWRITE, &oldProtect)) {
        std::memcpy(reinterpret_cast<void*>(addr), replacement, replaceLen);
        VirtualProtect(reinterpret_cast<LPVOID>(addr), replaceLen, oldProtect, &oldProtect);
        return true;
    }
    return false;
}

void StripHeightAndWeightUnitStrings() {
    s_PatchedHeightStr = PatchStringChecked(ADDR_STR_HEIGHT_CM, "<%number#1> cm", PATCH_STR_HEIGHT_CM);
    s_PatchedWeightStr = PatchStringChecked(ADDR_STR_WEIGHT_KG, "<%number#1> kg", PATCH_STR_WEIGHT_KG);
}

void RestoreHeightAndWeightUnitStrings() {
    if (s_PatchedHeightStr) {
        PatchStringChecked(ADDR_STR_HEIGHT_CM, "<%number#1>[COMMENT", ORIG_STR_HEIGHT_CM);
        s_PatchedHeightStr = false;
    }
    if (s_PatchedWeightStr) {
        PatchStringChecked(ADDR_STR_WEIGHT_KG, "<%number#1>[COMMENT", ORIG_STR_WEIGHT_KG);
        s_PatchedWeightStr = false;
    }
}

void WriteCAIntoVariant(void* outVariant, int16_t ca) {
    uint8_t tempVariant[32] = { 0 };
    VariantSetInt16(tempVariant, static_cast<int>(ca));
    VariantAssign(outVariant, tempVariant);
    VariantDtor(tempVariant);
}

bool TryReadActualPlayerCA(uintptr_t actualPlayer, int16_t* outCA) {
    if (!IsReadablePtr(reinterpret_cast<const void*>(actualPlayer), 0x22)) return false;
    uintptr_t vtable = *reinterpret_cast<uintptr_t*>(actualPlayer);
    if (vtable < 0x00400000 || vtable > 0x01800000) return false;

    int16_t ca     = *reinterpret_cast<int16_t*>(actualPlayer + 0x14);
    int16_t pa     = *reinterpret_cast<int16_t*>(actualPlayer + 0x16);
    int16_t height = *reinterpret_cast<int16_t*>(actualPlayer + 0x1E);

    if (ca <= 0 || ca > 200 || pa == 0 || pa < -10 || pa > 200 || height < 120 || height > 230) {
        return false;
    }

    if (outCA) *outCA = ca;
    return true;
}

// Called at 0x0053C861 in place of PERSON::get_height() (ECX = PERSON*)
uint8_t __fastcall GetPlayerProfileHeightOrCA(void* person) {
    using GetByte_t = uint8_t(__thiscall*)(void*);
    using GetPtr_t  = void*(__thiscall*)(void*);

    uintptr_t vtable = *reinterpret_cast<uintptr_t*>(person);
    auto origGetHeight = *reinterpret_cast<GetByte_t*>(vtable + 0x1E4);
    uint8_t height = origGetHeight(person);

    auto getPlayerObj = *reinterpret_cast<GetPtr_t*>(vtable + 0x284);
    uintptr_t playerObj = reinterpret_cast<uintptr_t>(getPlayerObj(person));

    if (IsReadablePtr(reinterpret_cast<const void*>(playerObj), 0x30)) {
        const uint32_t* d = reinterpret_cast<const uint32_t*>(playerObj);
        LogSerDebug("SerHeight: person=0x%p h=%u playerObj=0x%08X [0]=0x%08X [1]=0x%08X [2]=0x%08X [3]=0x%08X [4]=0x%08X [5]=0x%08X [6]=0x%08X [7]=0x%08X",
                    person, height, playerObj, d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7]);

        // 1. Check inline subobjects inside PLAYER (playerObj + 0x00..+0x40) for ACTUAL_PLAYER
        for (int off = 0x00; off <= 0x40; off += 4) {
            int16_t ca = 0;
            if (TryReadActualPlayerCA(playerObj + off, &ca)) {
                return static_cast<uint8_t>(ca);
            }
        }
        // 2. Check direct pointer fields on PLAYER (playerObj + 0x00..+0x20) -> ACTUAL_PLAYER*
        for (int off = 0x00; off <= 0x20; off += 4) {
            uintptr_t subPtr = *reinterpret_cast<uintptr_t*>(playerObj + off);
            int16_t ca = 0;
            if (TryReadActualPlayerCA(subPtr, &ca)) {
                return static_cast<uint8_t>(ca);
            }
        }
    } else {
        LogSerDebug("SerHeight: person=0x%p h=%u playerObj=0x%08X (unreadable)", person, height, playerObj);
    }

    return height;
}

void PatchSerializeProfileHeightCall() {
    uint8_t* site = reinterpret_cast<uint8_t*>(ADDR_SERIALIZE_HEIGHT_CALL);
    if (!IsReadablePtr(site, 6)) {
        LogSerDebug("PatchSite: site 0x%08X unreadable", ADDR_SERIALIZE_HEIGHT_CALL);
        return;
    }

    uint8_t b0 = site[0], b1 = site[1];
    if (std::memcmp(site, s_OrigSerializeBytes, 6) != 0) {
        LogSerDebug("PatchSite: mismatch at 0x%08X (%02X %02X %02X %02X %02X %02X)",
                    ADDR_SERIALIZE_HEIGHT_CALL, site[0], site[1], site[2], site[3], site[4], site[5]);
        return;
    }

    DWORD oldProtect = 0;
    if (VirtualProtect(site, 6, PAGE_EXECUTE_READWRITE, &oldProtect)) {
        uintptr_t target = reinterpret_cast<uintptr_t>(&GetPlayerProfileHeightOrCA);
        int32_t rel32 = static_cast<int32_t>(target - (ADDR_SERIALIZE_HEIGHT_CALL + 5));
        site[0] = 0xE8; // CALL rel32
        std::memcpy(site + 1, &rel32, 4);
        site[5] = 0x90; // NOP
        VirtualProtect(site, 6, oldProtect, &oldProtect);
        s_PatchedSerializeCall = true;
    }

    LogSerDebug("PatchSite: patched=%d orig=%02X %02X", s_PatchedSerializeCall ? 1 : 0, b0, b1);
}

void RestoreSerializeProfileHeightCall() {
    if (!s_PatchedSerializeCall) return;
    uint8_t* site = reinterpret_cast<uint8_t*>(ADDR_SERIALIZE_HEIGHT_CALL);
    DWORD oldProtect = 0;
    if (VirtualProtect(site, 6, PAGE_EXECUTE_READWRITE, &oldProtect)) {
        std::memcpy(site, s_OrigSerializeBytes, 6);
        VirtualProtect(site, 6, oldProtect, &oldProtect);
        s_PatchedSerializeCall = false;
    }
}

// Squad View & Search Tables (0x009D4BB0)
bool __fastcall Hooked_ActualPlayerGetProp(int* propObj, void* /*edx*/, uint32_t fourCC, void* outVariant) {
    if (propObj) {
        uintptr_t actualPlayer = reinterpret_cast<uintptr_t>(propObj) - 0x10;
        int16_t ca = 0;
        if (TryReadActualPlayerCA(actualPlayer, &ca)) {
            if (fourCC == 0x50686569 && outVariant) { // 'Phei' -> replace Height with CA
                WriteCAIntoVariant(outVariant, ca);
                return true;
            }
        }
    }

    return Original_ActualPlayerGetProp(propObj, fourCC, outVariant);
}

} // namespace

void InitUIHelperHooks() {
    if (!g_Config.ShowCAAndPAInProfile) {
        return;
    }

    StripHeightAndWeightUnitStrings();
    PatchSerializeProfileHeightCall();
    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_ACTUAL_PLAYER_GET_PROP),
        reinterpret_cast<LPVOID>(&Hooked_ActualPlayerGetProp),
        reinterpret_cast<LPVOID*>(&Original_ActualPlayerGetProp)
    );
}

void RemoveUIHelperHooks() {
    if (Original_ActualPlayerGetProp) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_ACTUAL_PLAYER_GET_PROP));
        Original_ActualPlayerGetProp = nullptr;
    }
    RestoreSerializeProfileHeightCall();
    RestoreHeightAndWeightUnitStrings();
}

