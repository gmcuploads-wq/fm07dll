#include "ui_helper.h"
#include "config.h"
#include "MinHook.h"
#include <windows.h>
#include <cstdint>
#include <cstring>

namespace {

constexpr uintptr_t ADDR_ACTUAL_PLAYER_GET_PROP = 0x009D4BB0; // Squad View & tables (__thiscall, RET 8)
constexpr uintptr_t ADDR_SERIALIZE_PROFILE      = 0x0053C540; // Server-side profile serializer (__cdecl)
constexpr uintptr_t ADDR_PROFILE_DESERIALIZE    = 0x00546760; // Client-side profile packet reader (__thiscall, RET 4)
constexpr uintptr_t ADDR_VARIANT_SET_INT16      = 0x00DF43B0; // __thiscall, 1 stack arg (RET 4)
constexpr uintptr_t ADDR_VARIANT_ASSIGN         = 0x00DF1C80; // __thiscall, 1 stack arg (RET 4)
constexpr uintptr_t ADDR_VARIANT_DTOR           = 0x00DF1C70; // __thiscall, 0 stack args (RET)

constexpr uintptr_t ADDR_STR_HEIGHT_CM          = 0x012BDBBC; // "<%number#1> cm[COMMENT..."
constexpr uintptr_t ADDR_STR_WEIGHT_KG          = 0x012C3FE4; // "<%number#1> kg[COMMENT..."
constexpr uintptr_t ADDR_STR_LABEL_HEIGHT       = 0x0133BB4C; // "Height[COMMENT - label for showing a player's height]"
constexpr uintptr_t ADDR_STR_LABEL_WEIGHT       = 0x0133AF4C; // "Weight[COMMENT - label for showing a player's weight]"

constexpr const char* ORIG_STR_HEIGHT_CM    = "<%number#1> cm[COMMENT - height of a player in centimetres]";
constexpr const char* PATCH_STR_HEIGHT_CM   = "<%number#1>[COMMENT - height of a player in centimetres]";
constexpr const char* ORIG_STR_WEIGHT_KG    = "<%number#1> kg[COMMENT - weight of a player in kgs]";
constexpr const char* PATCH_STR_WEIGHT_KG   = "<%number#1>[COMMENT - weight of a player in kgs]";

constexpr const char* ORIG_STR_LABEL_HEIGHT  = "Height[COMMENT - label for showing a player's height]";
constexpr const char* PATCH_STR_LABEL_HEIGHT = "CA[COMMENT - label for showing a player's height]";
constexpr const char* ORIG_STR_LABEL_WEIGHT  = "Weight[COMMENT - label for showing a player's weight]";
constexpr const char* PATCH_STR_LABEL_WEIGHT = "PA[COMMENT - label for showing a player's weight]";

using GetProperty_t        = bool(__thiscall*)(int* propObj, uint32_t fourCC, void* outVariant);
using SerializeProfile_t   = uint8_t(__cdecl*)(uint32_t param_1, int* person, uint32_t param_3, int param_4, uint32_t param_5);
using DeserializeProfile_t = void(__thiscall*)(void* panel, int msg);
using VariantSetInt16_t    = void(__thiscall*)(void* variant, int value);
using VariantAssign_t      = void(__thiscall*)(void* dstVariant, const void* srcVariant);
using VariantDtor_t        = void(__thiscall*)(void* variant);

GetProperty_t        Original_ActualPlayerGetProp = nullptr;
SerializeProfile_t   Original_SerializeProfile    = nullptr;
DeserializeProfile_t Original_DeserializeProfile  = nullptr;

const VariantSetInt16_t VariantSetInt16 = reinterpret_cast<VariantSetInt16_t>(ADDR_VARIANT_SET_INT16);
const VariantAssign_t   VariantAssign   = reinterpret_cast<VariantAssign_t>(ADDR_VARIANT_ASSIGN);
const VariantDtor_t     VariantDtor     = reinterpret_cast<VariantDtor_t>(ADDR_VARIANT_DTOR);

struct LastProfileSnapshot {
    int16_t height = 0;
    int16_t pa     = 0;
    int16_t ca     = 0;
};

LastProfileSnapshot s_LastSerializedPlayer{};
SRWLOCK             s_SnapshotLock = SRWLOCK_INIT;

bool s_PatchedHeightStr   = false;
bool s_PatchedWeightStr   = false;
bool s_PatchedHeightLabel = false;
bool s_PatchedWeightLabel = false;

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

inline void* ResolvePersonBase(void* person) {
    if (!person || !IsReadablePtr(person, 8)) return nullptr;
    uintptr_t p = reinterpret_cast<uintptr_t>(person);
    uintptr_t vbptr = *reinterpret_cast<uintptr_t*>(p + 4);
    if (IsReadablePtr(reinterpret_cast<void*>(vbptr), 8)) {
        int32_t offset = *reinterpret_cast<int32_t*>(vbptr + 4);
        if (offset > 0 && offset <= 0x2000) {
            void* baseObj = reinterpret_cast<void*>(p + 4 + offset);
            if (IsReadablePtr(baseObj, 8)) return baseObj;
        }
    }
    return person;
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
    s_PatchedHeightStr   = PatchStringChecked(ADDR_STR_HEIGHT_CM,    "<%number#1> cm", PATCH_STR_HEIGHT_CM);
    s_PatchedWeightStr   = PatchStringChecked(ADDR_STR_WEIGHT_KG,    "<%number#1> kg", PATCH_STR_WEIGHT_KG);
    s_PatchedHeightLabel = PatchStringChecked(ADDR_STR_LABEL_HEIGHT, "Height[",        PATCH_STR_LABEL_HEIGHT);
    s_PatchedWeightLabel = PatchStringChecked(ADDR_STR_LABEL_WEIGHT, "Weight[",        PATCH_STR_LABEL_WEIGHT);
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
    if (s_PatchedHeightLabel) {
        PatchStringChecked(ADDR_STR_LABEL_HEIGHT, "CA[", ORIG_STR_LABEL_HEIGHT);
        s_PatchedHeightLabel = false;
    }
    if (s_PatchedWeightLabel) {
        PatchStringChecked(ADDR_STR_LABEL_WEIGHT, "PA[", ORIG_STR_LABEL_WEIGHT);
        s_PatchedWeightLabel = false;
    }
}

void WriteCAIntoVariant(void* outVariant, int16_t ca) {
    uint8_t tempVariant[32] = { 0 };
    VariantSetInt16(tempVariant, static_cast<int>(ca));
    VariantAssign(outVariant, tempVariant);
    VariantDtor(tempVariant);
}

// Validates ACTUAL_PLAYER CA and PA. Height check is optional and decoupled.
bool TryReadActualPlayerStats(uintptr_t actualPlayer, int16_t* outCA, int16_t* outPA = nullptr, int16_t* outHeight = nullptr) {
    if (!IsReadablePtr(reinterpret_cast<const void*>(actualPlayer), 0x20)) return false;
    uintptr_t vtable = *reinterpret_cast<uintptr_t*>(actualPlayer);
    if (vtable < 0x00400000 || vtable > 0x01800000) return false;

    int16_t ca = *reinterpret_cast<int16_t*>(actualPlayer + 0x14);
    int16_t pa = *reinterpret_cast<int16_t*>(actualPlayer + 0x16);

    if (ca <= 0 || ca > 200 || pa == 0 || pa < -10 || pa > 200) {
        return false;
    }

    if (outCA) *outCA = ca;
    if (outPA) *outPA = pa;
    if (outHeight) {
        int16_t height = *reinterpret_cast<int16_t*>(actualPlayer + 0x1E);
        *outHeight = (height >= 120 && height <= 230) ? height : 0;
    }
    return true;
}

// 1. Squad View & Search Tables (0x009D4BB0)
bool __fastcall Hooked_ActualPlayerGetProp(int* propObj, void* /*edx*/, uint32_t fourCC, void* outVariant) {
    if (propObj) {
        uintptr_t actualPlayer = reinterpret_cast<uintptr_t>(propObj) - 0x10;
        int16_t ca = 0;
        if (TryReadActualPlayerStats(actualPlayer, &ca)) {
            if (fourCC == 0x50686569 && outVariant) { // 'Phei' -> replace Height with CA
                WriteCAIntoVariant(outVariant, ca);
                return true;
            }
        }
    }

    return Original_ActualPlayerGetProp(propObj, fourCC, outVariant);
}

// 2. Server-Side Profile Serializer (0x0053C540)
uint8_t __cdecl Hooked_SerializeProfile(uint32_t param_1, int* person, uint32_t param_3, int param_4, uint32_t param_5) {
    using GetPtr_t = void*(__thiscall*)(void*);

    void* personBase = ResolvePersonBase(person);
    if (personBase != nullptr && IsReadablePtr(personBase, 8)) {
        uintptr_t vtable = *reinterpret_cast<uintptr_t*>(personBase);

        void* playerObj = nullptr;
        // Probe vtable + 0x284 (ACTUAL_PLAYER* getter)
        if (IsReadablePtr(reinterpret_cast<const void*>(vtable + 0x284), 4)) {
            uintptr_t fn = *reinterpret_cast<uintptr_t*>(vtable + 0x284);
            if (fn >= 0x00400000 && fn <= 0x01800000) {
                void* candidate = reinterpret_cast<GetPtr_t>(fn)(personBase);
                int16_t testCA = 0;
                if (candidate && TryReadActualPlayerStats(reinterpret_cast<uintptr_t>(candidate), &testCA)) {
                    playerObj = candidate;
                }
            }
        }
        // Fallback: probe vtable + 0x290 (PLAYER* getter)
        if (!playerObj && IsReadablePtr(reinterpret_cast<const void*>(vtable + 0x290), 4)) {
            uintptr_t fn = *reinterpret_cast<uintptr_t*>(vtable + 0x290);
            if (fn >= 0x00400000 && fn <= 0x01800000) {
                void* candidate = reinterpret_cast<GetPtr_t>(fn)(personBase);
                int16_t testCA = 0;
                if (candidate && TryReadActualPlayerStats(reinterpret_cast<uintptr_t>(candidate), &testCA)) {
                    playerObj = candidate;
                }
            }
        }

        if (playerObj != nullptr) {
            int16_t ca = 0, pa = 0, height = 0;
            if (TryReadActualPlayerStats(reinterpret_cast<uintptr_t>(playerObj), &ca, &pa, &height)) {
                AcquireSRWLockExclusive(&s_SnapshotLock);
                s_LastSerializedPlayer = { height, pa, ca };
                ReleaseSRWLockExclusive(&s_SnapshotLock);
            }
        }
    }

    return Original_SerializeProfile(param_1, person, param_3, param_4, param_5);
}

// 3. Client-Side Profile Panel Deserializer (0x00546760)
void __fastcall Hooked_DeserializeProfile(void* panel, void* /*edx*/, int msg) {
    Original_DeserializeProfile(panel, msg);

    if (!IsReadablePtr(panel, 0x143A)) return;

    uintptr_t p = reinterpret_cast<uintptr_t>(panel);
    uint8_t isPlayer = *reinterpret_cast<uint8_t*>(p + 0x1364);
    if (isPlayer == 0) return;

    int16_t* heightPtr = reinterpret_cast<int16_t*>(p + 0x1436);
    int16_t  height    = *heightPtr;
    int16_t  pa        = *reinterpret_cast<int16_t*>(p + 0x1438);

    AcquireSRWLockShared(&s_SnapshotLock);
    int16_t snapCA     = s_LastSerializedPlayer.ca;
    int16_t snapPA     = s_LastSerializedPlayer.pa;
    int16_t snapHeight = s_LastSerializedPlayer.height;
    ReleaseSRWLockShared(&s_SnapshotLock);

    if (snapCA > 0 && snapPA == pa && (snapHeight == 0 || snapHeight == height)) {
        *heightPtr = snapCA;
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
        reinterpret_cast<LPVOID>(ADDR_SERIALIZE_PROFILE),
        reinterpret_cast<LPVOID>(&Hooked_SerializeProfile),
        reinterpret_cast<LPVOID*>(&Original_SerializeProfile)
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
    if (Original_SerializeProfile) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_SERIALIZE_PROFILE));
        Original_SerializeProfile = nullptr;
    }
    if (Original_DeserializeProfile) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_PROFILE_DESERIALIZE));
        Original_DeserializeProfile = nullptr;
    }
    RestoreHeightAndWeightUnitStrings();

    AcquireSRWLockExclusive(&s_SnapshotLock);
    s_LastSerializedPlayer = {};
    ReleaseSRWLockExclusive(&s_SnapshotLock);
}
