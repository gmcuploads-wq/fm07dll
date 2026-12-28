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
constexpr uintptr_t ADDR_FILTER_HEIGHT_MATCHES  = 0x008AC460; // Height ('phei') filter evaluator (__thiscall, RET 4)
constexpr uintptr_t ADDR_FILTER_WEIGHT_MATCHES  = 0x008AFB40; // Weight ('pwei') filter evaluator (__thiscall, RET 4)

constexpr uintptr_t ADDR_VARIANT_SET_INT16      = 0x00DF43B0; // __thiscall, 1 stack arg (RET 4)
constexpr uintptr_t ADDR_VARIANT_GET_INT16      = 0x00DF1D20; // __thiscall() -> int16_t
constexpr uintptr_t ADDR_VARIANT_GET_INT32      = 0x00DF1E80; // __thiscall() -> int32_t
constexpr uintptr_t ADDR_VARIANT_ASSIGN         = 0x00DF1C80; // __thiscall, 1 stack arg (RET 4)
constexpr uintptr_t ADDR_VARIANT_DTOR           = 0x00DF1C70; // __thiscall, 0 stack args (RET)
constexpr uintptr_t ADDR_VARIANT_CTOR           = 0x00DF42E0; // __thiscall()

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

constexpr uint32_t FOURCC_FMNV = 0x666D6E76; // 'fmnv'
constexpr uint32_t FOURCC_FMXV = 0x666D7876; // 'fmxv'

using GetProperty_t        = bool(__thiscall*)(int* propObj, uint32_t fourCC, void* outVariant);
using SerializeProfile_t   = uint8_t(__cdecl*)(uint32_t param_1, int* person, uint32_t param_3, int param_4, uint32_t param_5);
using DeserializeProfile_t = void(__thiscall*)(void* panel, int msg);
using FilterRuleMatches_t  = bool(__thiscall*)(void* ruleObj, void* person);
using FilterRuleGetProp_t  = uint32_t(__thiscall*)(void* ruleObj, uint32_t fourCC, void* outVariant);

using VariantSetInt16_t    = void(__thiscall*)(void* variant, int value);
using VariantGetInt16_t    = int16_t(__thiscall*)(void* variant);
using VariantGetInt32_t    = int32_t(__thiscall*)(void* variant);
using VariantAssign_t      = void(__thiscall*)(void* dstVariant, const void* srcVariant);
using VariantDtor_t        = void(__thiscall*)(void* variant);
using VariantCtor_t        = void(__thiscall*)(void* variant);

GetProperty_t        Original_ActualPlayerGetProp = nullptr;
SerializeProfile_t   Original_SerializeProfile    = nullptr;
DeserializeProfile_t Original_DeserializeProfile  = nullptr;
FilterRuleMatches_t  Original_FilterHeightMatches = nullptr;
FilterRuleMatches_t  Original_FilterWeightMatches = nullptr;

const VariantSetInt16_t VariantSetInt16 = reinterpret_cast<VariantSetInt16_t>(ADDR_VARIANT_SET_INT16);
const VariantGetInt16_t VariantGetInt16 = reinterpret_cast<VariantGetInt16_t>(ADDR_VARIANT_GET_INT16);
const VariantGetInt32_t VariantGetInt32 = reinterpret_cast<VariantGetInt32_t>(ADDR_VARIANT_GET_INT32);
const VariantAssign_t   VariantAssign   = reinterpret_cast<VariantAssign_t>(ADDR_VARIANT_ASSIGN);
const VariantDtor_t     VariantDtor     = reinterpret_cast<VariantDtor_t>(ADDR_VARIANT_DTOR);
const VariantCtor_t     VariantCtor     = reinterpret_cast<VariantCtor_t>(ADDR_VARIANT_CTOR);

struct LastProfileSnapshot {
    int16_t height = 0;
    int16_t pa     = 0;
    int16_t ca     = 0;
};

LastProfileSnapshot s_LastSerializedPlayer{};
bool s_PatchedHeightStr    = false;
bool s_PatchedWeightStr    = false;
bool s_PatchedHeightLabel  = false;
bool s_PatchedWeightLabel  = false;
bool s_PatchedFilterBounds = false;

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

bool PatchBytesChecked(uintptr_t addr, const uint8_t* expected, const uint8_t* replacement, size_t len) {
    if (!IsReadablePtr(reinterpret_cast<const void*>(addr), len)) return false;
    if (std::memcmp(reinterpret_cast<const void*>(addr), expected, len) != 0) return false;

    DWORD oldProtect = 0;
    if (VirtualProtect(reinterpret_cast<LPVOID>(addr), len, PAGE_EXECUTE_READWRITE, &oldProtect)) {
        std::memcpy(reinterpret_cast<void*>(addr), replacement, len);
        VirtualProtect(reinterpret_cast<LPVOID>(addr), len, oldProtect, &oldProtect);
        return true;
    }
    return false;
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

void PatchFilterDropdownLoops() {
    // 1. Height ('phei' at 0x008AC540): 157..198 -> 1..200
    const uint8_t expHeiStart[] = { 0xBF, 0x9D, 0x00, 0x00, 0x00 }; // MOV EDI, 0x9D
    const uint8_t newHeiStart[] = { 0xBF, 0x01, 0x00, 0x00, 0x00 }; // MOV EDI, 1
    const uint8_t expHeiEnd[]   = { 0x66, 0x81, 0xFF, 0xC6, 0x00 }; // CMP DI, 0xC6
    const uint8_t newHeiEnd[]   = { 0x66, 0x81, 0xFF, 0xC8, 0x00 }; // CMP DI, 200

    // 2. Weight ('pwei' at 0x008AFC10): 60..100 (step 4) -> 1..200 (step 1)
    const uint8_t expWeiStart[] = { 0xBE, 0x3C, 0x00, 0x00, 0x00 }; // MOV ESI, 0x3C
    const uint8_t newWeiStart[] = { 0xBE, 0x01, 0x00, 0x00, 0x00 }; // MOV ESI, 1
    const uint8_t expWeiStepEnd[] = {
        0x83, 0xC6, 0x04,             // ADD ESI, 4
        0x83, 0xC7, 0x04,             // ADD EDI, 4
        0x66, 0x83, 0xFE, 0x64        // CMP SI, 0x64
    };
    const uint8_t newWeiStepEnd[] = {
        0x46, 0x90, 0x90,             // INC ESI; NOP; NOP
        0x47,                         // INC EDI
        0x81, 0xFE, 0xC8, 0x00, 0x00, 0x00 // CMP ESI, 200
    };

    bool h1 = PatchBytesChecked(0x008AC5CD, expHeiStart,   newHeiStart,   sizeof(expHeiStart));
    bool h2 = PatchBytesChecked(0x008AC627, expHeiEnd,     newHeiEnd,     sizeof(expHeiEnd));
    bool w1 = PatchBytesChecked(0x008AFC8C, expWeiStart,   newWeiStart,   sizeof(expWeiStart));
    bool w2 = PatchBytesChecked(0x008AFCC5, expWeiStepEnd, newWeiStepEnd, sizeof(expWeiStepEnd));
    s_PatchedFilterBounds = (h1 && h2 && w1 && w2);
}

void RestoreFilterDropdownLoops() {
    if (!s_PatchedFilterBounds) return;

    const uint8_t expHeiStart[] = { 0xBF, 0x9D, 0x00, 0x00, 0x00 };
    const uint8_t newHeiStart[] = { 0xBF, 0x01, 0x00, 0x00, 0x00 };
    const uint8_t expHeiEnd[]   = { 0x66, 0x81, 0xFF, 0xC6, 0x00 };
    const uint8_t newHeiEnd[]   = { 0x66, 0x81, 0xFF, 0xC8, 0x00 };

    const uint8_t expWeiStart[] = { 0xBE, 0x3C, 0x00, 0x00, 0x00 };
    const uint8_t newWeiStart[] = { 0xBE, 0x01, 0x00, 0x00, 0x00 };
    const uint8_t expWeiStepEnd[] = { 0x83, 0xC6, 0x04, 0x83, 0xC7, 0x04, 0x66, 0x83, 0xFE, 0x64 };
    const uint8_t newWeiStepEnd[] = { 0x46, 0x90, 0x90, 0x47, 0x81, 0xFE, 0xC8, 0x00, 0x00, 0x00 };

    PatchBytesChecked(0x008AC5CD, newHeiStart,   expHeiStart,   sizeof(expHeiStart));
    PatchBytesChecked(0x008AC627, newHeiEnd,     expHeiEnd,     sizeof(expHeiEnd));
    PatchBytesChecked(0x008AFC8C, newWeiStart,   expWeiStart,   sizeof(expWeiStart));
    PatchBytesChecked(0x008AFCC5, newWeiStepEnd, expWeiStepEnd, sizeof(expWeiStepEnd));
    s_PatchedFilterBounds = false;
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

void WriteInt16IntoVariant(void* outVariant, int16_t val) {
    uint8_t tempVariant[32] = { 0 };
    VariantSetInt16(tempVariant, static_cast<int>(val));
    VariantAssign(outVariant, tempVariant);
    VariantDtor(tempVariant);
}

bool TryReadActualPlayerStats(uintptr_t actualPlayer, int16_t* outCA, int16_t* outPA = nullptr, int16_t* outHeight = nullptr) {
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

uintptr_t GetActualPlayerFromPerson(void* person) {
    using GetPtr_t = void*(__thiscall*)(void*);
    if (!IsReadablePtr(person, 0x08)) return 0;
    uintptr_t vtable = *reinterpret_cast<uintptr_t*>(person);
    if (!IsReadablePtr(reinterpret_cast<const void*>(vtable + 0x284), 4)) return 0;
    auto getActualPlayer = *reinterpret_cast<GetPtr_t*>(vtable + 0x284);
    return reinterpret_cast<uintptr_t>(getActualPlayer(person));
}

int ReadRuleIntProperty(void* ruleObj, uint32_t fourCC) {
    if (!IsReadablePtr(ruleObj, 0x20)) return 0;
    uintptr_t vtable = *reinterpret_cast<uintptr_t*>(ruleObj);
    if (!IsReadablePtr(reinterpret_cast<const void*>(vtable + 0x24), 4)) return 0;

    uint8_t var[32] = { 0 };
    VariantCtor(var);

    auto getProp = *reinterpret_cast<FilterRuleGetProp_t*>(vtable + 0x24);
    getProp(ruleObj, fourCC, var);

    int32_t val32 = VariantGetInt32(var);
    int16_t val16 = VariantGetInt16(var);
    VariantDtor(var);

    if (val32 >= 1 && val32 <= 200) return val32;
    if (val16 >= 1 && val16 <= 200) return static_cast<int>(val16);
    return (val32 != 0) ? val32 : static_cast<int>(val16);
}

bool EvaluateFilterRuleAgainstPlayer(void* ruleObj, void* person, bool checkPA) {
    uintptr_t actualPlayer = GetActualPlayerFromPerson(person);
    int16_t ca = 0, pa = 0;
    if (!TryReadActualPlayerStats(actualPlayer, &ca, &pa)) {
        return false;
    }

    int targetVal = checkPA ? static_cast<int>(pa) : static_cast<int>(ca);
    int maxVal    = ReadRuleIntProperty(ruleObj, FOURCC_FMXV);
    int minVal    = ReadRuleIntProperty(ruleObj, FOURCC_FMNV);

    uint8_t op = *reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(ruleObj) + 0x1A);
    if (op == 0x04) {
        return targetVal >= minVal;
    }
    if (op == 0x08) {
        return targetVal <= maxVal;
    }
    return (targetVal >= minVal) && (targetVal <= maxVal);
}

// 1. Squad View & Search Tables (0x009D4BB0)
bool __fastcall Hooked_ActualPlayerGetProp(int* propObj, void* /*edx*/, uint32_t fourCC, void* outVariant) {
    if (propObj && outVariant) {
        uintptr_t actualPlayer = reinterpret_cast<uintptr_t>(propObj) - 0x10;
        int16_t ca = 0, pa = 0;
        if (TryReadActualPlayerStats(actualPlayer, &ca, &pa)) {
            if (fourCC == 0x50686569) { // 'Phei' -> replace Height with CA
                WriteInt16IntoVariant(outVariant, ca);
                return true;
            }
            if (fourCC == 0x50776569) { // 'Pwei' -> replace Weight with PA
                WriteInt16IntoVariant(outVariant, pa);
                return true;
            }
        }
    }

    return Original_ActualPlayerGetProp(propObj, fourCC, outVariant);
}

// 2. Server-Side Profile Serializer (0x0053C540)
uint8_t __cdecl Hooked_SerializeProfile(uint32_t param_1, int* person, uint32_t param_3, int param_4, uint32_t param_5) {
    uintptr_t actualPlayer = GetActualPlayerFromPerson(person);
    int16_t ca = 0, pa = 0, height = 0;
    if (TryReadActualPlayerStats(actualPlayer, &ca, &pa, &height)) {
        s_LastSerializedPlayer = { height, pa, ca };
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

    if (s_LastSerializedPlayer.ca > 0 &&
        s_LastSerializedPlayer.height == height &&
        s_LastSerializedPlayer.pa == pa) {
        *heightPtr = s_LastSerializedPlayer.ca;
    }
}

// 4. Filter Rule Predicates ('phei' = CA, 'pwei' = PA)
bool __fastcall Hooked_FilterHeightMatches(void* ruleObj, void* /*edx*/, void* person) {
    return EvaluateFilterRuleAgainstPlayer(ruleObj, person, false);
}

bool __fastcall Hooked_FilterWeightMatches(void* ruleObj, void* /*edx*/, void* person) {
    return EvaluateFilterRuleAgainstPlayer(ruleObj, person, true);
}

} // namespace

void InitUIHelperHooks() {
    if (!g_Config.ShowCAAndPAInProfile) {
        return;
    }

    StripHeightAndWeightUnitStrings();
    PatchFilterDropdownLoops();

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
    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_FILTER_HEIGHT_MATCHES),
        reinterpret_cast<LPVOID>(&Hooked_FilterHeightMatches),
        reinterpret_cast<LPVOID*>(&Original_FilterHeightMatches)
    );
    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_FILTER_WEIGHT_MATCHES),
        reinterpret_cast<LPVOID>(&Hooked_FilterWeightMatches),
        reinterpret_cast<LPVOID*>(&Original_FilterWeightMatches)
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
    if (Original_FilterHeightMatches) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_FILTER_HEIGHT_MATCHES));
        Original_FilterHeightMatches = nullptr;
    }
    if (Original_FilterWeightMatches) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_FILTER_WEIGHT_MATCHES));
        Original_FilterWeightMatches = nullptr;
    }
    RestoreFilterDropdownLoops();
    RestoreHeightAndWeightUnitStrings();
    s_LastSerializedPlayer = {};
}
