#include "league_helper.h"
#include "config.h"
#include "MinHook.h"
#include <windows.h>
#include <cstdint>
#include <cstring>

namespace {
    // Shared engine functions (0x00400000 base)
    constexpr uintptr_t ADDR_COMP_SET_PLAYABLE    = 0x00C1B440; // __thiscall void SetPlayable(void* thisPtr, uint8_t playable)
    constexpr uintptr_t ADDR_COMP_GET_DETAIL_LVL  = 0x00C1FF10; // __thiscall uint8_t GetDetailLevel(void* thisPtr, char checkTmdl, char flag)
    constexpr uintptr_t ADDR_ADD_PLAYABLE_COMP    = 0x00C3A060; // __thiscall void AddPlayableComp(void* settings, uint32_t uid, int tier, int flags)

    // Call sites inside FUN_00c3b240 that call FUN_00c1ff10 on top-level competitions:
    constexpr uintptr_t CALLSITE_DETAIL_LVL_1     = 0x00C3B2BC; // E8 4F 4C FE FF -> CALL 0x00C1FF10
    constexpr uintptr_t CALLSITE_DETAIL_LVL_2     = 0x00C3B2CC; // E8 3F 4C FE FF -> CALL 0x00C1FF10

    // Call site inside FUN_00c3e710 (0x00C3E96C..0x00C3E975) that calls [vtable + 0x2C4]:
    // 00c3e96c: 8B 06 8B CE FF 90 C4 02 00 00 (10 bytes)
    constexpr uintptr_t CALLSITE_POST_INIT_2C4    = 0x00C3E96C;

    // Stage promotion/relegation rule helpers inside 0x00D109D0
    constexpr uintptr_t ADDR_STAGE_ADD_PROMO      = 0x00C7C1F0; // __thiscall void AddPromoRule(void* stageDef, uint32_t targetUid, int spots, int flags)
    constexpr uintptr_t ADDR_STAGE_ADD_RELEG      = 0x00C7C250; // __thiscall void AddRelegRule(void* stageDef, uint32_t targetUid, int spots, int flags)
    constexpr uintptr_t ADDR_STAGE_ADD_PLAYOFF    = 0x00C7C2A0; // __thiscall void AddPlayoffRule(void* stageDef, int pos, void* playoffDef)

    // Switzerland hooks & vtable addresses
    constexpr uintptr_t ADDR_SWI_GET_SETTINGS     = 0x00D0FA70; // __cdecl void* swi_get_settings()
    constexpr uintptr_t ADDR_SWI_FIRST_LEAGUE     = 0x00D106E0; // __fastcall void* ctor(void* thisPtr)
    constexpr uintptr_t ADDR_SWI_LOAD_GROUP_TEAMS = 0x00D10490; // __thiscall uint32_t LoadTeamsAndStage(void* thisPtr, uint32_t stageId)
    constexpr uintptr_t ADDR_SWI_BUILD_STAGE_DEF  = 0x00D109D0; // __thiscall void* BuildStageDef(void* thisPtr, char stageId, int16_t* numTeams)

    constexpr uintptr_t VTABLE_PTR_SWI_PARENT     = 0x0139C654; // PTR_FUN_0139c654 (Swiss 1. Liga Parent 0x24734 vtable)
    constexpr uintptr_t VTABLE_PTR_SWI_GROUP      = 0x0139C324; // PTR_FUN_0139c324 (Swiss 1. Liga Child Group vtable)
    constexpr uintptr_t VTABLE_SWI_PARENT_INIT    = 0x0139C78C; // +0x138 (vanilla: 0x00C97020 stub)
    constexpr uintptr_t ORIG_SWI_PARENT_INIT      = 0x00C97020;

    // PTR_FUN_0139c324 (Swiss 1. Liga Child Group 0x575b24..26 vtable) slot +0x140:
    constexpr uintptr_t VTABLE_SWI_GROUP_STAGEDEF = 0x0139C464; // +0x140 (vanilla: 0x00EB3990 returns 0)
    constexpr uintptr_t ORIG_SWI_GROUP_STAGEDEF   = 0x00EB3990;

    using CompSetPlayable_t   = void (__thiscall*)(void* thisPtr, uint8_t playable);
    using CompGetDetailLvl_t  = uint8_t (__thiscall*)(void* thisPtr, char checkTmdl, char flag);
    using AddPlayableComp_t   = void (__thiscall*)(void* settings, uint32_t uid, int tier, int flags);
    using SwiLoadGroupTeams_t = uint32_t (__thiscall*)(void* thisPtr, uint32_t stageId);
    using GetSettings_t       = void* (__cdecl*)();
    using ContainerCtor_t     = void* (__fastcall*)(void* thisPtr);

    using StageAddPromo_t     = void (__thiscall*)(void* stageDef, uint32_t targetUid, int spots, int flags);
    using StageAddReleg_t     = void (__thiscall*)(void* stageDef, uint32_t targetUid, int spots, int flags);
    using StageAddPlayoff_t   = void (__thiscall*)(void* stageDef, int pos, void* playoffDef);

    auto Native_CompSetPlayable   = reinterpret_cast<CompSetPlayable_t>(ADDR_COMP_SET_PLAYABLE);
    auto Native_CompGetDetailLvl  = reinterpret_cast<CompGetDetailLvl_t>(ADDR_COMP_GET_DETAIL_LVL);
    auto Native_AddPlayableComp   = reinterpret_cast<AddPlayableComp_t>(ADDR_ADD_PLAYABLE_COMP);
    auto Native_SwiLoadGroupTeams = reinterpret_cast<SwiLoadGroupTeams_t>(ADDR_SWI_LOAD_GROUP_TEAMS);

    GetSettings_t     Original_SwiGetSettings   = nullptr;
    ContainerCtor_t   Original_SwiFirstLeague   = nullptr;
    StageAddPromo_t   Original_StageAddPromo    = nullptr;
    StageAddReleg_t   Original_StageAddReleg    = nullptr;
    StageAddPlayoff_t Original_StageAddPlayoff  = nullptr;

    thread_local bool g_BuildingSwiGroupStage = false;

    void WriteProtectedBytes(uintptr_t addr, const void* src, size_t len) {
        DWORD oldProt = 0;
        if (VirtualProtect(reinterpret_cast<LPVOID>(addr), len, PAGE_EXECUTE_READWRITE, &oldProt)) {
            std::memcpy(reinterpret_cast<void*>(addr), src, len);
            VirtualProtect(reinterpret_cast<LPVOID>(addr), len, oldProt, &oldProt);
            FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<LPCVOID>(addr), len);
        }
    }

    void PatchRel32Call(uintptr_t callSiteAddr, uintptr_t targetAddr) {
        int32_t rel32 = static_cast<int32_t>(targetAddr - (callSiteAddr + 5));
        WriteProtectedBytes(callSiteAddr + 1, &rel32, sizeof(rel32));
    }

    // Safe wrapper for 0x00C3E96C ([vtable + 0x2C4]): skips SUB_COMP objects (0x0139C324) whose vtable ends at +0x2C0
    void __fastcall Safe_PostInit2C4(void* compPtr) {
        if (compPtr == nullptr) return;
        uintptr_t vtable = *reinterpret_cast<uintptr_t*>(compPtr);
        if (vtable == VTABLE_PTR_SWI_GROUP) {
            return;
        }
        using Fn2C4_t = void (__thiscall*)(void*);
        auto fn = *reinterpret_cast<Fn2C4_t*>(vtable + 0x2C4);
        if (fn != nullptr) {
            fn(compPtr);
        }
    }

    void PatchPostInit2C4Call(bool enable) {
        // Original 10 bytes at 0x00C3E96C:
        // 8B 06          MOV EAX, [ESI]
        // 8B CE          MOV ECX, ESI
        // FF 90 C4 02 00 00 CALL [EAX + 0x2C4]
        static constexpr uint8_t kOrigBytes[10] = { 0x8B, 0x06, 0x8B, 0xCE, 0xFF, 0x90, 0xC4, 0x02, 0x00, 0x00 };
        if (enable) {
            uint8_t patch[10] = {
                0x8B, 0xCE,                         // MOV ECX, ESI
                0xE8, 0x00, 0x00, 0x00, 0x00,       // CALL Safe_PostInit2C4
                0x90, 0x90, 0x90                    // NOP x3
            };
            int32_t rel32 = static_cast<int32_t>(reinterpret_cast<uintptr_t>(&Safe_PostInit2C4) - (CALLSITE_POST_INIT_2C4 + 2 + 5));
            std::memcpy(&patch[3], &rel32, sizeof(rel32));
            WriteProtectedBytes(CALLSITE_POST_INIT_2C4, patch, sizeof(patch));
        } else {
            WriteProtectedBytes(CALLSITE_POST_INIT_2C4, kOrigBytes, sizeof(kOrigBytes));
        }
    }

    uint8_t __fastcall Safe_CompGetDetailLvl(void* thisPtr, void* /*edx*/, char checkTmdl, char flag) {
        if (thisPtr != nullptr && *reinterpret_cast<uintptr_t*>(thisPtr) == VTABLE_PTR_SWI_PARENT) {
            return 1;
        }
        return Native_CompGetDetailLvl(thisPtr, checkTmdl, flag);
    }

    void __fastcall Hooked_StageAddPromo(void* stageDef, void* /*edx*/, uint32_t targetUid, int spots, int flags) {
        if (g_BuildingSwiGroupStage) {
            Original_StageAddPromo(stageDef, 0x21AA2, 1, flags);
            return;
        }
        Original_StageAddPromo(stageDef, targetUid, spots, flags);
    }

    void __fastcall Hooked_StageAddReleg(void* stageDef, void* /*edx*/, uint32_t targetUid, int spots, int flags) {
        if (g_BuildingSwiGroupStage) {
            return;
        }
        Original_StageAddReleg(stageDef, targetUid, spots, flags);
    }

    void __fastcall Hooked_StageAddPlayoff(void* stageDef, void* /*edx*/, int pos, void* playoffDef) {
        if (g_BuildingSwiGroupStage) {
            return;
        }
        Original_StageAddPlayoff(stageDef, pos, playoffDef);
    }

    // Virtual slot +0x138 on PTR_FUN_0139c654 (Swiss 1. Liga Parent Container 0x24734):
    // __thiscall void fn(void* thisPtr, uint32_t param_2) -> pops 4 bytes (ret 4)
    void __fastcall SwiFirstLeague_InitTeams(void* parentPtr, void* /*edx*/, uint32_t /*flag*/) {
        if (parentPtr == nullptr) return;
        uintptr_t base   = reinterpret_cast<uintptr_t>(parentPtr);
        void**    groups = *reinterpret_cast<void***>(base + 0x1C8);
        uint8_t   count  = *reinterpret_cast<uint8_t*>(base + 0x1CC);

        if (groups != nullptr && count <= 8) {
            g_BuildingSwiGroupStage = true;
            for (uint8_t i = 0; i < count; ++i) {
                if (groups[i] != nullptr) {
                    uintptr_t grpBase = reinterpret_cast<uintptr_t>(groups[i]);
                    *reinterpret_cast<uint8_t*>(grpBase + 0x7D) = 1;
                    *reinterpret_cast<uint8_t*>(grpBase + 0x84) = 1;
                    Native_CompSetPlayable(groups[i], 1);
                    Native_SwiLoadGroupTeams(groups[i], 0);
                }
            }
            g_BuildingSwiGroupStage = false;
        }
    }

    void PatchSwissVtable(bool enable) {
        uintptr_t initFn       = enable ? reinterpret_cast<uintptr_t>(&SwiFirstLeague_InitTeams) : ORIG_SWI_PARENT_INIT;
        uintptr_t stageDefFn   = enable ? ADDR_SWI_BUILD_STAGE_DEF : ORIG_SWI_GROUP_STAGEDEF;
        uintptr_t detailTarget = enable ? reinterpret_cast<uintptr_t>(&Safe_CompGetDetailLvl) : ADDR_COMP_GET_DETAIL_LVL;

        WriteProtectedBytes(VTABLE_SWI_PARENT_INIT,    &initFn,       sizeof(initFn));
        WriteProtectedBytes(VTABLE_SWI_GROUP_STAGEDEF, &stageDefFn,   sizeof(stageDefFn));
        PatchRel32Call(CALLSITE_DETAIL_LVL_1, detailTarget);
        PatchRel32Call(CALLSITE_DETAIL_LVL_2, detailTarget);
        PatchPostInit2C4Call(enable);
    }

    void PatchSwissMinTeamsBytes(bool enable) {
        constexpr uintptr_t kMaxTeamImmAddrs[3] = { 0x00D0FC16, 0x00D0FC2F, 0x00D0FC48 };
        constexpr uintptr_t kMinTeamImmAddrs[3] = { 0x00D0FC18, 0x00D0FC31, 0x00D0FC4A };
        constexpr uintptr_t kParentImmAddrs[3]  = { 0x00D0FC1A, 0x00D0FC33, 0x00D0FC4C };

        uint8_t  maxByte   = enable ? 0xFE : 0xFF;
        uint8_t  minByte   = enable ? 0x10 : 0x08;
        uint32_t parentVal = enable ? 0x00000000 : 0x0000031E;

        for (int i = 0; i < 3; ++i) {
            WriteProtectedBytes(kMaxTeamImmAddrs[i], &maxByte,   sizeof(maxByte));
            WriteProtectedBytes(kMinTeamImmAddrs[i], &minByte,   sizeof(minByte));
            WriteProtectedBytes(kParentImmAddrs[i],  &parentVal, sizeof(parentVal));
        }
    }

    // ========================================================================
    // Switzerland (Tier 3: Swiss First League Groups 1-3)
    // ========================================================================
    void* __cdecl Hooked_SwiGetSettings() {
        void* settings = Original_SwiGetSettings();
        if (settings != nullptr && g_Config.EnableSwissFirstLeague) {
            Native_AddPlayableComp(settings, 0x24734, 2, 2);
        }
        return settings;
    }

    void* __fastcall Hooked_SwiFirstLeague(void* thisPtr) {
        void* obj = Original_SwiFirstLeague(thisPtr);
        if (obj != nullptr && g_Config.EnableSwissFirstLeague) {
            *reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(obj) + 0x7D) = 1;
            Native_CompSetPlayable(obj, 1);
        }
        return obj;
    }
}

namespace LeagueHelper {
    void InstallHooks() {
        if (g_Config.EnableSwissFirstLeague) {
            PatchSwissMinTeamsBytes(true);
            PatchSwissVtable(true);
            MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_SWI_GET_SETTINGS),  reinterpret_cast<LPVOID>(&Hooked_SwiGetSettings),  reinterpret_cast<LPVOID*>(&Original_SwiGetSettings));
            MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_SWI_FIRST_LEAGUE),  reinterpret_cast<LPVOID>(&Hooked_SwiFirstLeague),  reinterpret_cast<LPVOID*>(&Original_SwiFirstLeague));
            MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_STAGE_ADD_PROMO),   reinterpret_cast<LPVOID>(&Hooked_StageAddPromo),   reinterpret_cast<LPVOID*>(&Original_StageAddPromo));
            MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_STAGE_ADD_RELEG),   reinterpret_cast<LPVOID>(&Hooked_StageAddReleg),   reinterpret_cast<LPVOID*>(&Original_StageAddReleg));
            MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_STAGE_ADD_PLAYOFF), reinterpret_cast<LPVOID>(&Hooked_StageAddPlayoff), reinterpret_cast<LPVOID*>(&Original_StageAddPlayoff));
        }
    }

    void RemoveHooks() {
        if (g_Config.EnableSwissFirstLeague) {
            PatchSwissVtable(false);
            PatchSwissMinTeamsBytes(false);
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_SWI_GET_SETTINGS));
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_SWI_FIRST_LEAGUE));
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_STAGE_ADD_PROMO));
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_STAGE_ADD_RELEG));
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_STAGE_ADD_PLAYOFF));
        }
    }
}
