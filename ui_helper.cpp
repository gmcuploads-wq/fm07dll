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
constexpr uintptr_t ADDR_FILTER_HEIGHT_PROP     = 0x008AC540; // Height ('phei') filter rule property getter (__thiscall, RET 8)
constexpr uintptr_t ADDR_FILTER_WEIGHT_MATCHES  = 0x008AFB40; // Weight ('pwei') filter evaluator (__thiscall, RET 4)
constexpr uintptr_t ADDR_FILTER_WEIGHT_PROP     = 0x008AFC10; // Weight ('pwei') filter rule property getter (__thiscall, RET 8)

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

// Filter dropdown ('itms') item list builder helpers
constexpr uintptr_t ADDR_GLOBAL_ALLOC_CTX       = 0x004C8E50; // __cdecl -> void*
constexpr uintptr_t ADDR_GET_ALLOCATOR          = 0x00DE1EB0; // __thiscall -> void*
constexpr uintptr_t ADDR_CREATE_ITEM_LIST       = 0x00E663E0; // __thiscall(int count, uint32_t tag) -> void*
constexpr uintptr_t ADDR_ADD_DROPDOWN_ITEM      = 0x00E641C0; // __thiscall(void* str, int val, uint32_t tag1, uint32_t tag2)
constexpr uintptr_t ADDR_STRING_CTOR            = 0x00DD4490; // __thiscall()
constexpr uintptr_t ADDR_STRING_DTOR            = 0x00DD44D0; // __thiscall()
constexpr uintptr_t ADDR_FORMAT_HEIGHT_STR      = 0x006808A0; // __cdecl(void* outStr, int16_t val) -> formats plain integer when cm is stripped
constexpr uintptr_t ADDR_VARIANT_SET_OBJ        = 0x00DF45A0; // __thiscall(void* obj)

constexpr uint32_t FOURCC_ITMS = 0x69746D73; // 'itms'
constexpr uint32_t FOURCC_FMNV = 0x666D6E76; // 'fmnv'
constexpr uint32_t FOURCC_FMXV = 0x666D7876; // 'fmxv'
constexpr uint32_t FOURCC_NONE = 0x4E4F4E45; // 'NONE'
constexpr uint32_t FOURCC_NULL = 0x4E554C4C; // 'NULL'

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
using GlobalAllocCtx_t     = void*(__cdecl*)();
using GetAllocator_t       = void*(__thiscall*)(void* ctx);
using CreateItemList_t     = void*(__thiscall*)(void* alloc, int count, uint32_t tag);
using AddDropdownItem_t    = void(__thiscall*)(void* list, void* str, int val, uint32_t tag1, uint32_t tag2);
using StringCtor_t         = void(__thiscall*)(void* str);
using StringDtor_t         = void(__thiscall*)(void* str);
using FormatHeightStr_t    = void(__cdecl*)(void* outStr, int16_t val);
using VariantSetObj_t      = void(__thiscall*)(void* variant, void* obj);

GetProperty_t        Original_ActualPlayerGetProp = nullptr;
SerializeProfile_t   Original_SerializeProfile    = nullptr;
DeserializeProfile_t Original_DeserializeProfile  = nullptr;
FilterRuleMatches_t  Original_FilterHeightMatches = nullptr;
FilterRuleGetProp_t  Original_FilterHeightProp    = nullptr;
FilterRuleMatches_t  Original_FilterWeightMatches = nullptr;
FilterRuleGetProp_t  Original_FilterWeightProp    = nullptr;

const VariantSetInt16_t VariantSetInt16  = reinterpret_cast<VariantSetInt16_t>(ADDR_VARIANT_SET_INT16);
const VariantGetInt16_t VariantGetInt16  = reinterpret_cast<VariantGetInt16_t>(ADDR_VARIANT_GET_INT16);
const VariantGetInt32_t VariantGetInt32  = reinterpret_cast<VariantGetInt32_t>(ADDR_VARIANT_GET_INT32);
const VariantAssign_t   VariantAssign    = reinterpret_cast<VariantAssign_t>(ADDR_VARIANT_ASSIGN);
const VariantDtor_t     VariantDtor      = reinterpret_cast<VariantDtor_t>(ADDR_VARIANT_DTOR);
const VariantCtor_t     VariantCtor      = reinterpret_cast<VariantCtor_t>(ADDR_VARIANT_CTOR);
const GlobalAllocCtx_t  GlobalAllocCtx   = reinterpret_cast<GlobalAllocCtx_t>(ADDR_GLOBAL_ALLOC_CTX);
const GetAllocator_t    GetAllocator     = reinterpret_cast<GetAllocator_t>(ADDR_GET_ALLOCATOR);
const CreateItemList_t  CreateItemList   = reinterpret_cast<CreateItemList_t>(ADDR_CREATE_ITEM_LIST);
const AddDropdownItem_t AddDropdownItem  = reinterpret_cast<AddDropdownItem_t>(ADDR_ADD_DROPDOWN_ITEM);
const StringCtor_t      StringCtor       = reinterpret_cast<StringCtor_t>(ADDR_STRING_CTOR);
const StringDtor_t      StringDtor       = reinterpret_cast<StringDtor_t>(ADDR_STRING_DTOR);
const FormatHeightStr_t FormatHeightStr  = reinterpret_cast<FormatHeightStr_t>(ADDR_FORMAT_HEIGHT_STR);
const VariantSetObj_t   VariantSetObj    = reinterpret_cast<VariantSetObj_t>(ADDR_VARIANT_SET_OBJ);

struct LastProfileSnapshot {
    int16_t height = 0;
    int16_t pa     = 0;
    int16_t ca     = 0;
};

LastProfileSnapshot s_LastSerializedPlayer{};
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

uint32_t BuildNumericFilterDropdown(void* outVariant, int minVal, int maxVal) {
    void* ctx   = GlobalAllocCtx();
    void* alloc = ctx ? GetAllocator(ctx) : nullptr;
    void* list  = alloc ? CreateItemList(alloc, 0, FOURCC_NULL) : nullptr;

    uint8_t strBuf[32] = { 0 };
    StringCtor(strBuf);

    for (int val = minVal; val <= maxVal; ++val) {
        FormatHeightStr(strBuf, static_cast<int16_t>(val));
        if (list) {
            AddDropdownItem(list, strBuf, val, FOURCC_NONE, FOURCC_NULL);
        }
    }

    uint8_t tempVariant[32] = { 0 };
    VariantSetObj(tempVariant, list);
    VariantAssign(outVariant, tempVariant);
    VariantDtor(tempVariant);
    StringDtor(strBuf);
    return 1;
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
// Captures the live player's (height, pa, ca) right as the profile packet is serialized.
uint8_t __cdecl Hooked_SerializeProfile(uint32_t param_1, int* person, uint32_t param_3, int param_4, uint32_t param_5) {
    uintptr_t actualPlayer = GetActualPlayerFromPerson(person);
    int16_t ca = 0, pa = 0, height = 0;
    if (TryReadActualPlayerStats(actualPlayer, &ca, &pa, &height)) {
        s_LastSerializedPlayer = { height, pa, ca };
    }

    return Original_SerializeProfile(param_1, person, param_3, param_4, param_5);
}

// 3. Client-Side Profile Panel Deserializer (0x00546760)
// Replaces panel Height (+0x1436) with the captured live CA when (height, pa) matches.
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

// 4. Filter Rule Dropdown Items & Predicates ('phei' = CA, 'pwei' = PA)
uint32_t __fastcall Hooked_FilterHeightProp(void* ruleObj, void* /*edx*/, uint32_t fourCC, void* outVariant) {
    if (fourCC == FOURCC_ITMS && outVariant) {
        return BuildNumericFilterDropdown(outVariant, 1, 200);
    }
    return Original_FilterHeightProp(ruleObj, fourCC, outVariant);
}

bool __fastcall Hooked_FilterHeightMatches(void* ruleObj, void* /*edx*/, void* person) {
    return EvaluateFilterRuleAgainstPlayer(ruleObj, person, false);
}

uint32_t __fastcall Hooked_FilterWeightProp(void* ruleObj, void* /*edx*/, uint32_t fourCC, void* outVariant) {
    if (fourCC == FOURCC_ITMS && outVariant) {
        return BuildNumericFilterDropdown(outVariant, 1, 200);
    }
    return Original_FilterWeightProp(ruleObj, fourCC, outVariant);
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
        reinterpret_cast<LPVOID>(ADDR_FILTER_HEIGHT_PROP),
        reinterpret_cast<LPVOID>(&Hooked_FilterHeightProp),
        reinterpret_cast<LPVOID*>(&Original_FilterHeightProp)
    );
    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_FILTER_WEIGHT_MATCHES),
        reinterpret_cast<LPVOID>(&Hooked_FilterWeightMatches),
        reinterpret_cast<LPVOID*>(&Original_FilterWeightMatches)
    );
    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_FILTER_WEIGHT_PROP),
        reinterpret_cast<LPVOID>(&Hooked_FilterWeightProp),
        reinterpret_cast<LPVOID*>(&Original_FilterWeightProp)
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
    if (Original_FilterHeightProp) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_FILTER_HEIGHT_PROP));
        Original_FilterHeightProp = nullptr;
    }
    if (Original_FilterWeightMatches) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_FILTER_WEIGHT_MATCHES));
        Original_FilterWeightMatches = nullptr;
    }
    if (Original_FilterWeightProp) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_FILTER_WEIGHT_PROP));
        Original_FilterWeightProp = nullptr;
    }
    RestoreHeightAndWeightUnitStrings();
    s_LastSerializedPlayer = {};
}
