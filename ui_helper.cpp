#include "ui_helper.h"
#include "config.h"
#include "MinHook.h"
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <unordered_map>

namespace {

constexpr uintptr_t ADDR_G_DATABASE             = 0x0183FE98;
constexpr uintptr_t ADDR_DB_INITIALIZED         = 0x0183FFEC;
constexpr uintptr_t ADDR_ACTUAL_PLAYER_GET_PROP = 0x009D4BB0; // Squad View & tables (__thiscall, RET 8)
constexpr uintptr_t ADDR_PROFILE_DESERIALIZE    = 0x00546760; // Profile packet reader (__thiscall, RET 4)
constexpr uintptr_t ADDR_VARIANT_SET_INT16      = 0x00DF43B0;
constexpr uintptr_t ADDR_VARIANT_ASSIGN         = 0x00DF1C80;
constexpr uintptr_t ADDR_VARIANT_DTOR           = 0x00DF1C70;
constexpr uintptr_t ADDR_STR_HEIGHT_CM          = 0x012BDBBC;
constexpr uintptr_t ADDR_STR_WEIGHT_KG          = 0x012C3FE4;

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

std::unordered_map<int32_t, int16_t> s_PlayerCACache;
void** s_TrackedPersonArray = nullptr;
int    s_TrackedPersonCount = 0;
bool   s_PatchedHeightStr   = false;
bool   s_PatchedWeightStr   = false;
int    s_DebugLogCount      = 0;

void LogUIDebug(const char* fmt, ...) {
    if (s_DebugLogCount >= 40) return;
    FILE* f = nullptr;
    if (fopen_s(&f, "fm07_ui_debug.log", "a") == 0 && f) {
        va_list args;
        va_start(args, fmt);
        std::vfprintf(f, fmt, args);
        va_end(args);
        std::fprintf(f, "\n");
        std::fclose(f);
        ++s_DebugLogCount;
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

bool TryReadActualPlayerCA(uintptr_t actualPlayer, int16_t* outCA, int16_t* outPA = nullptr, int16_t* outHeight = nullptr) {
    if (!IsReadablePtr(reinterpret_cast<const void*>(actualPlayer), 0x22)) return false;
    uintptr_t vtable = *reinterpret_cast<uintptr_t*>(actualPlayer);
    if (vtable < 0x00400000 || vtable > 0x01800000) return false;

    int16_t ca     = *reinterpret_cast<int16_t*>(actualPlayer + 0x14);
    int16_t pa     = *reinterpret_cast<int16_t*>(actualPlayer + 0x16);
    int16_t height = *reinterpret_cast<int16_t*>(actualPlayer + 0x1E);

    if (ca <= 0 || ca > 200 || pa == 0 || pa < -10 || pa > 200 || height < 120 || height > 230) {
        return false;
    }

    if (outCA)     *outCA     = ca;
    if (outPA)     *outPA     = pa;
    if (outHeight) *outHeight = height;
    return true;
}

// Harvest UID -> CA directly from live ACTUAL_PLAYER objects seen in 0x009D4BB0
void CacheCAFromLiveActualPlayer(uintptr_t actualPlayer, int16_t ca) {
    // Check common UID / back-pointer fields on ACTUAL_PLAYER (+0x04..+0x12)
    for (int off = 0x04; off <= 0x10; off += 4) {
        int32_t val = *reinterpret_cast<int32_t*>(actualPlayer + off);
        if (val > 100 && val < 200000000) {
            s_PlayerCACache[val] = ca;
        }
        // If it's a pointer to outer PERSON, read PERSON UID at +0x08 and +0x18
        if (IsReadablePtr(reinterpret_cast<const void*>(static_cast<uintptr_t>(val)), 0x20)) {
            int32_t u08 = *reinterpret_cast<int32_t*>(static_cast<uintptr_t>(val) + 0x08);
            int32_t u18 = *reinterpret_cast<int32_t*>(static_cast<uintptr_t>(val) + 0x18);
            if (u08 > 100 && u08 < 200000000) s_PlayerCACache[u08] = ca;
            if (u18 > 100 && u18 < 200000000) s_PlayerCACache[u18] = ca;
        }
    }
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

int16_t LookupCAFromDatabaseByUID(int32_t targetUid, int16_t expectedHeight, int16_t expectedPA) {
    auto cached = s_PlayerCACache.find(targetUid);
    if (cached != s_PlayerCACache.end()) {
        return cached->second;
    }

    if (targetUid <= 0 || *reinterpret_cast<uint8_t*>(ADDR_DB_INITIALIZED) == 0) {
        return 0;
    }

    void** rawPersons = nullptr;
    int    personCnt  = 0;

    uintptr_t dbPtr = *reinterpret_cast<uintptr_t*>(ADDR_G_DATABASE);
    bool foundArray = false;
    if (IsReadablePtr(reinterpret_cast<void*>(dbPtr), 0x14)) {
        uintptr_t personTable = *reinterpret_cast<uintptr_t*>(dbPtr + 0x0C);
        foundArray = TryResolvePersonArray(personTable, &rawPersons, &personCnt);
    }
    if (!foundArray) {
        uintptr_t personTable = *reinterpret_cast<uintptr_t*>(ADDR_G_DATABASE + 0x0C);
        foundArray = TryResolvePersonArray(personTable, &rawPersons, &personCnt);
    }

    if (!foundArray) {
        LogUIDebug("LookupCA: failed to resolve personArray (dbPtr=0x%08X)", dbPtr);
        return 0;
    }

    if (rawPersons != s_TrackedPersonArray || personCnt != s_TrackedPersonCount) {
        s_PlayerCACache.clear();
        s_TrackedPersonArray = rawPersons;
        s_TrackedPersonCount = personCnt;
    }

    for (int i = 0; i < personCnt; ++i) {
        uint8_t* person = reinterpret_cast<uint8_t*>(rawPersons[i]);
        if (!IsReadablePtr(person, 0x30)) continue;

        int32_t uid18 = *reinterpret_cast<int32_t*>(person + 0x18);
        int32_t uid08 = *reinterpret_cast<int32_t*>(person + 0x08);
        if (uid18 != targetUid && uid08 != targetUid) continue;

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

        for (int off = 0x60; off <= 0x140; off += 4) {
            uintptr_t candInline = reinterpret_cast<uintptr_t>(person) + off;
            int16_t ca = 0, pa = 0, height = 0;
            if (TryReadActualPlayerCA(candInline, &ca, &pa, &height) &&
                pa == expectedPA && height == expectedHeight) {
                s_PlayerCACache[targetUid] = ca;
                return ca;
            }
        }

        LogUIDebug("LookupCA: found person UID=%d (u08=%d u18=%d) but no matching ACTUAL_PLAYER (h=%d pa=%d)",
                   targetUid, uid08, uid18, expectedHeight, expectedPA);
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
            CacheCAFromLiveActualPlayer(actualPlayer, ca);
            if (fourCC == 0x50686569 && outVariant) { // 'Phei' -> replace Height with CA
                WriteCAIntoVariant(outVariant, ca);
                return true;
            }
        }
    }

    return Original_ActualPlayerGetProp(propObj, fourCC, outVariant);
}

// 2. Player Personal / Profile Screen (0x00546760)
// Scans a live object pointer (and its direct sub-pointers) for an ACTUAL_PLAYER matching (height, pa)
int16_t FindCAFromObjectPtr(uintptr_t objPtr, int16_t expectedHeight, int16_t expectedPA) {
    if (!IsReadablePtr(reinterpret_cast<const void*>(objPtr), 0x40)) {
        return 0;
    }

    // 1. Check inline offsets inside objPtr (+0x00..+0x160)
    for (int off = 0x00; off <= 0x160; off += 4) {
        uintptr_t candInline = objPtr + off;
        int16_t ca = 0, pa = 0, height = 0;
        if (TryReadActualPlayerCA(candInline, &ca, &pa, &height) &&
            pa == expectedPA && height == expectedHeight) {
            return ca;
        }
    }

    // 2. Check 1-level pointer fields inside objPtr (+0x00..+0xB0)
    for (int off = 0x00; off <= 0xB0; off += 4) {
        if (!IsReadablePtr(reinterpret_cast<const void*>(objPtr + off), 4)) break;
        uintptr_t subPtr = *reinterpret_cast<uintptr_t*>(objPtr + off);
        int16_t ca = 0, pa = 0, height = 0;
        if (TryReadActualPlayerCA(subPtr, &ca, &pa, &height) &&
            pa == expectedPA && height == expectedHeight) {
            return ca;
        }
    }

    return 0;
}

// 2. Player Personal / Profile Screen (0x00546760)
void __fastcall Hooked_DeserializeProfile(void* panel, void* /*edx*/, int msg) {
    Original_DeserializeProfile(panel, msg);

    if (!IsReadablePtr(panel, 0x143A)) return;

    uintptr_t p = reinterpret_cast<uintptr_t>(panel);
    uint8_t isPlayer   = *reinterpret_cast<uint8_t*>(p + 0x1364);
    if (isPlayer == 0) return;

    int16_t* heightPtr = reinterpret_cast<int16_t*>(p + 0x1436);
    int16_t  height    = *heightPtr;
    int16_t  pa        = *reinterpret_cast<int16_t*>(p + 0x1438);

    if (height < 120 || height > 230 || pa == 0 || pa < -10 || pa > 200) {
        return;
    }

    int16_t ca = 0;

    // 1. Check if panel already deserialized CA right next to height (+0x1436) and pa (+0x1438)
    int16_t candBefore = *reinterpret_cast<int16_t*>(p + 0x1434);
    int16_t candAfter  = IsReadablePtr(reinterpret_cast<void*>(p + 0x143A), 2)
                         ? *reinterpret_cast<int16_t*>(p + 0x143A) : 0;
    if (candBefore > 0 && candBefore <= 200) {
        ca = candBefore;
    } else if (candAfter > 0 && candAfter <= 200) {
        ca = candAfter;
    }

    // 2. Scan pointers stored on the panel (such as +0x1294) for the player's ACTUAL_PLAYER subobject
    if (ca <= 0) {
        for (int off = 0x1280; off <= 0x1360; off += 4) {
            uintptr_t ptrVal = *reinterpret_cast<uintptr_t*>(p + off);
            ca = FindCAFromObjectPtr(ptrVal, height, pa);
            if (ca > 0 && ca <= 200) {
                break;
            }
        }
    }

    // 3. Fallback: scan the global database matching (height, pa) + check if +0x1294 is actually a UID
    if (ca <= 0) {
        int32_t maybeUid = *reinterpret_cast<int32_t*>(p + 0x1294);
        ca = LookupCAFromDatabaseByUID(maybeUid, height, pa);
    }

    LogUIDebug("DeserializeProfile: resolved ca=%d (candBefore=%d candAfter=%d ptr1294=0x%08X h=%d pa=%d)",
               ca, candBefore, candAfter, *reinterpret_cast<uint32_t*>(p + 0x1294), height, pa);

    if (ca > 0 && ca <= 200) {
        *heightPtr = ca;
    }
}


} // namespace

void InitUIHelperHooks() {
    if (!g_Config.ShowCAAndPAInProfile) return;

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
