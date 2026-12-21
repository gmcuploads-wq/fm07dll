#include "ui_helper.h"
#include "config.h"
#include "MinHook.h"
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <unordered_map>

namespace {

constexpr uintptr_t ADDR_G_DATABASE             = 0x0183FE98; // Global database pointer
constexpr uintptr_t ADDR_DB_INITIALIZED         = 0x0183FFEC; // uint8_t (1 when DB is loaded)
constexpr uintptr_t ADDR_ACTUAL_PLAYER_GET_PROP = 0x009D4BB0; // Squad View & tables (__thiscall, RET 8)
constexpr uintptr_t ADDR_PROFILE_DESERIALIZE    = 0x00546760; // Profile packet reader (__thiscall, RET 4)
constexpr uintptr_t ADDR_VARIANT_SET_INT16      = 0x00DF43B0; // __thiscall, 1 stack arg (RET 4)
constexpr uintptr_t ADDR_VARIANT_ASSIGN         = 0x00DF1C80; // __thiscall, 1 stack arg (RET 4)
constexpr uintptr_t ADDR_VARIANT_DTOR           = 0x00DF1C70; // __thiscall, 0 stack args (RET)
constexpr uintptr_t ADDR_STR_HEIGHT_CM          = 0x012BDBBC; // "<%number#1> cm[COMMENT..."
constexpr uintptr_t ADDR_STR_WEIGHT_KG          = 0x012C3FE4; // "<%number#1> kg[COMMENT..."

constexpr const char* ORIG_STR_HEIGHT_CM  = "<%number#1> cm[COMMENT - height of a player in centimetres]";
constexpr const char* PATCH_STR_HEIGHT_CM = "<%number#1>[COMMENT - height of a player in centimetres]";
constexpr const char* ORIG_STR_WEIGHT_KG  = "<%number#1> kg[COMMENT - weight of a player in kgs]";
constexpr const char* PATCH_STR_WEIGHT_KG = "<%number#1>[COMMENT - weight of a player in kgs]";

using GetProperty_t        = bool(__thiscall*)(int* propObj, uint32_t fourCC, void* outVariant);
using DeserializeProfile_t = void(__thiscall*)(void* panel, int msg);
using VariantSetInt16_t    = void(__thiscall*)(void* variant, int value);
using VariantAssign_t      = void(__thiscall*)(void* dstVariant, const void* srcVariant);
using VariantDtor_t        = void(__thiscall*)(void* variant);

GetProperty_t        Original_ActualPlayerGetProp = nullptr;
DeserializeProfile_t Original_DeserializeProfile  = nullptr;

const VariantSetInt16_t VariantSetInt16 = reinterpret_cast<VariantSetInt16_t>(ADDR_VARIANT_SET_INT16);
const VariantAssign_t   VariantAssign   = reinterpret_cast<VariantAssign_t>(ADDR_VARIANT_ASSIGN);
const VariantDtor_t     VariantDtor     = reinterpret_cast<VariantDtor_t>(ADDR_VARIANT_DTOR);

// Exact Person UID -> CA cache
std::unordered_map<int32_t, int16_t> s_PlayerCACache;
void** s_TrackedPersonArray = nullptr;
int    s_TrackedPersonCount = 0;
bool   s_PatchedHeightStr   = false;
bool   s_PatchedWeightStr   = false;

bool IsReadablePtr(const void* ptr, size_t size) {
    uintptr_t addr = reinterpret_cast<uintptr_t>(ptr);
    if (addr < 0x10000 || addr > 0x7FFEFFFF || size == 0 || addr > UINTPTR_MAX - size) {
        return false;
    }

    uintptr_t cur = addr;
    uintptr_t end = addr + size;
    while (cur < end) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(reinterpret_cast<const void*>(cur), &mbi, sizeof(mbi)) == 0) {
            return false;
        }
        if (mbi.State != MEM_COMMIT) {
            return false;
        }

        DWORD prot = mbi.Protect & 0xFF;
        bool readable = (prot == PAGE_READONLY || prot == PAGE_READWRITE ||
                         prot == PAGE_WRITECOPY || prot == PAGE_EXECUTE_READ ||
                         prot == PAGE_EXECUTE_READWRITE || prot == PAGE_EXECUTE_WRITECOPY);
        if (!readable) {
            return false;
        }

        uintptr_t regionEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (regionEnd <= cur) {
            return false;
        }
        cur = regionEnd;
    }
    return true;
}

bool PatchStringChecked(uintptr_t addr, const char* expectedPrefix, const char* replacement) {
    size_t expectedLen = std::strlen(expectedPrefix);
    size_t replaceLen  = std::strlen(replacement) + 1;
    if (!IsReadablePtr(reinterpret_cast<const void*>(addr), expectedLen)) {
        return false;
    }
    if (std::memcmp(reinterpret_cast<const void*>(addr), expectedPrefix, expectedLen) != 0) {
        return false;
    }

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

// Extracts CA from an ACTUAL_PLAYER subobject if valid
bool TryReadActualPlayerCA(uintptr_t actualPlayer, int16_t* outCA, int16_t* outPA = nullptr, int16_t* outHeight = nullptr) {
    if (!IsReadablePtr(reinterpret_cast<const void*>(actualPlayer), 0x22)) {
        return false;
    }
    uintptr_t vtable = *reinterpret_cast<uintptr_t*>(actualPlayer);
    if (vtable < 0x00400000 || vtable > 0x01800000) {
        return false;
    }

    int16_t ca     = *reinterpret_cast<int16_t*>(actualPlayer + 0x14);
    int16_t pa     = *reinterpret_cast<int16_t*>(actualPlayer + 0x16);
    int16_t height = *reinterpret_cast<int16_t*>(actualPlayer + 0x1E);

    // Allow negative PA (-10..-1) as well as 1..200
    if (ca <= 0 || ca > 200 || pa == 0 || pa < -10 || pa > 200 || height < 120 || height > 230) {
        return false;
    }

    if (outCA)     *outCA     = ca;
    if (outPA)     *outPA     = pa;
    if (outHeight) *outHeight = height;
    return true;
}

bool TryResolvePersonArray(uintptr_t tableBase, void*** outPersons, int* outCount) {
    if (!IsReadablePtr(reinterpret_cast<void*>(tableBase), 8)) return false;

    uintptr_t personArray = *reinterpret_cast<uintptr_t*>(tableBase + 0x04);
    if (!IsReadablePtr(reinterpret_cast<void*>(personArray), 12)) return false;

    void** rawPersons = *reinterpret_cast<void***>(personArray + 0x04);
    int    personCnt  = *reinterpret_cast<int*>(personArray + 0x08);
    if (personCnt <= 0 || personCnt > 500000 ||
        !IsReadablePtr(rawPersons, static_cast<size_t>(personCnt) * sizeof(void*))) {
        return false;
    }

    *outPersons = rawPersons;
    *outCount   = personCnt;
    return true;
}

// Resolves CA directly by Person UID from the global database person table
int16_t LookupCAFromDatabaseByUID(int32_t targetUid, int16_t expectedHeight, int16_t expectedPA) {
    if (targetUid <= 0 || *reinterpret_cast<uint8_t*>(ADDR_DB_INITIALIZED) == 0) {
        return 0;
    }

    void** rawPersons = nullptr;
    int    personCnt  = 0;

    // 1. Dereference G_DATABASE pointer first: (*(DATABASE**)0x0183FE98) + 0x0C
    uintptr_t dbPtr = *reinterpret_cast<uintptr_t*>(ADDR_G_DATABASE);
    bool foundArray = false;
    if (IsReadablePtr(reinterpret_cast<void*>(dbPtr), 0x14)) {
        uintptr_t personTable = *reinterpret_cast<uintptr_t*>(dbPtr + 0x0C);
        foundArray = TryResolvePersonArray(personTable, &rawPersons, &personCnt);
    }

    // 2. Fallback if 0x0183FE98 is a static struct base rather than a pointer
    if (!foundArray) {
        uintptr_t personTable = *reinterpret_cast<uintptr_t*>(ADDR_G_DATABASE + 0x0C);
        foundArray = TryResolvePersonArray(personTable, &rawPersons, &personCnt);
    }

    if (!foundArray) {
        return 0;
    }

    // Reset cache if a new save or database was loaded
    if (rawPersons != s_TrackedPersonArray || personCnt != s_TrackedPersonCount) {
        s_PlayerCACache.clear();
        s_TrackedPersonArray = rawPersons;
        s_TrackedPersonCount = personCnt;
    }

    auto cached = s_PlayerCACache.find(targetUid);
    if (cached != s_PlayerCACache.end()) {
        return cached->second;
    }

    for (int i = 0; i < personCnt; ++i) {
        uint8_t* person = reinterpret_cast<uint8_t*>(rawPersons[i]);
        if (!IsReadablePtr(person, 0x30)) continue;

        int32_t uid18 = *reinterpret_cast<int32_t*>(person + 0x18);
        int32_t uid08 = *reinterpret_cast<int32_t*>(person + 0x08);
        if (uid18 != targetUid && uid08 != targetUid) {
            continue;
        }

        // 1) Direct pointer fields on PERSON (+0x04..+0x98)
        for (int off = 0x04; off <= 0x98; off += 4) {
            if (!IsReadablePtr(person + off, 4)) break;
            uintptr_t candPtr = *reinterpret_cast<uintptr_t*>(person + off);
            int16_t ca = 0, pa = 0, height = 0;
            if (TryReadActualPlayerCA(candPtr, &ca, &pa, &height) &&
                pa == expectedPA && height == expectedHeight) {
                s_PlayerCACache[targetUid] = ca;
                return ca;
            }
        }

        // 2) Inline embedded ACTUAL_PLAYER subobject inside outer PLAYER (+0x60..+0x140)
        for (int off = 0x60; off <= 0x140; off += 4) {
            uintptr_t candInline = reinterpret_cast<uintptr_t>(person) + off;
            int16_t ca = 0, pa = 0, height = 0;
            if (TryReadActualPlayerCA(candInline, &ca, &pa, &height) &&
                pa == expectedPA && height == expectedHeight) {
                s_PlayerCACache[targetUid] = ca;
                return ca;
            }
        }

        break;
    }

    return 0;
}

// 1. Squad View & Search Tables (0x009D4BB0)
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

// 2. Player Personal / Profile Screen (0x00546760)
void __fastcall Hooked_DeserializeProfile(void* panel, void* /*edx*/, int msg) {
    Original_DeserializeProfile(panel, msg);

    if (!IsReadablePtr(panel, 0x143A)) return;

    uintptr_t p = reinterpret_cast<uintptr_t>(panel);

    // param_1[0x4d9] (+0x1364) is is_player; skip non-players/staff where +0x1436 is not deserialized
    uint8_t isPlayer = *reinterpret_cast<uint8_t*>(p + 0x1364);
    if (isPlayer == 0) return;

    // param_1[0x4a5] (+0x1294) is the verified Person UID from FUN_0052b700
    int32_t  personUid = *reinterpret_cast<int32_t*>(p + 0x1294);
    int16_t* heightPtr = reinterpret_cast<int16_t*>(p + 0x1436);
    int16_t  height    = *heightPtr;
    int16_t  pa        = *reinterpret_cast<int16_t*>(p + 0x1438);

    // Allow negative PA (-10..-1) as well as 1..200
    if (personUid > 0 && height >= 120 && height <= 230 && pa != 0 && pa >= -10 && pa <= 200) {
        int16_t ca = LookupCAFromDatabaseByUID(personUid, height, pa);
        if (ca > 0 && ca <= 200) {
            *heightPtr = ca;
        }
    }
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
    RestoreHeightAndWeightUnitStrings();
    s_PlayerCACache.clear();
    s_TrackedPersonArray = nullptr;
    s_TrackedPersonCount = 0;
}
