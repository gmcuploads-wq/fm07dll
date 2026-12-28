#include "league_helper.h"
#include "config.h"
#include "MinHook.h"
#include <windows.h>
#include <cstdint>
#include <cstring>

namespace {
    // Shared engine functions (0x00400000 base)
    constexpr uintptr_t ADDR_COMP_SET_PLAYABLE    = 0x00C1B440; // __thiscall void SetPlayable(void* thisPtr, uint8_t playable)
    constexpr uintptr_t ADDR_ADD_PLAYABLE_COMP    = 0x00C3A060; // __thiscall void AddPlayableComp(void* settings, uint32_t uid, int tier, int flags)
    constexpr uintptr_t ADDR_FM_NEW               = 0x00DCE630; // __cdecl void* fm_new(size_t bytes)
    constexpr uintptr_t ADDR_LEAGUE_STAGEDEF_CTOR = 0x00C86580; // __thiscall void* LeagueStageDefCtor(void* thisPtr)

    // Switzerland hooks & vtable addresses
    constexpr uintptr_t ADDR_SWI_GET_SETTINGS     = 0x00D0FA70; // __cdecl void* swi_get_settings()
    constexpr uintptr_t ADDR_SWI_FIRST_LEAGUE     = 0x00D106E0; // __fastcall void* ctor(void* thisPtr)
    constexpr uintptr_t ADDR_SWI_LOAD_GROUP_TEAMS = 0x00D10490; // __thiscall uint32_t LoadTeamsAndStage(void* thisPtr, uint32_t stageId)

    // PTR_FUN_0139c654 (Swiss 1. Liga Parent 0x24734 vtable) slot +0x138:
    constexpr uintptr_t VTABLE_SWI_PARENT_INIT    = 0x0139C78C; // +0x138 (vanilla: 0x00C97020 stub)
    constexpr uintptr_t ORIG_SWI_PARENT_INIT      = 0x00C97020;

    // PTR_FUN_0139c324 (Swiss 1. Liga Child Group 0x575b24..26 vtable) slot +0x140:
    constexpr uintptr_t VTABLE_SWI_GROUP_STAGEDEF = 0x0139C464; // +0x140 (vanilla: 0x00EB3990 returns 0)
    constexpr uintptr_t ORIG_SWI_GROUP_STAGEDEF   = 0x00EB3990;

    using CompSetPlayable_t      = void (__thiscall*)(void* thisPtr, uint8_t playable);
    using AddPlayableComp_t      = void (__thiscall*)(void* settings, uint32_t uid, int tier, int flags);
    using FmNew_t                = void* (__cdecl*)(size_t bytes);
    using LeagueStageDefCtor_t   = void* (__thiscall*)(void* thisPtr);
    using SwiLoadGroupTeams_t    = uint32_t (__thiscall*)(void* thisPtr, uint32_t stageId);
    using GetSettings_t          = void* (__cdecl*)();
    using ContainerCtor_t        = void* (__fastcall*)(void* thisPtr);

    auto Native_CompSetPlayable    = reinterpret_cast<CompSetPlayable_t>(ADDR_COMP_SET_PLAYABLE);
    auto Native_AddPlayableComp    = reinterpret_cast<AddPlayableComp_t>(ADDR_ADD_PLAYABLE_COMP);
    auto Native_FmNew              = reinterpret_cast<FmNew_t>(ADDR_FM_NEW);
    auto Native_LeagueStageDefCtor = reinterpret_cast<LeagueStageDefCtor_t>(ADDR_LEAGUE_STAGEDEF_CTOR);
    auto Native_SwiLoadGroupTeams  = reinterpret_cast<SwiLoadGroupTeams_t>(ADDR_SWI_LOAD_GROUP_TEAMS);

    GetSettings_t   Original_SwiGetSettings = nullptr;
    ContainerCtor_t Original_SwiFirstLeague = nullptr;

    void WriteProtectedBytes(uintptr_t addr, const void* src, size_t len) {
        DWORD oldProt = 0;
        if (VirtualProtect(reinterpret_cast<LPVOID>(addr), len, PAGE_EXECUTE_READWRITE, &oldProt)) {
            std::memcpy(reinterpret_cast<void*>(addr), src, len);
            VirtualProtect(reinterpret_cast<LPVOID>(addr), len, oldProt, &oldProt);
            FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<LPCVOID>(addr), len);
        }
    }

    // Virtual slot +0x140 on PTR_FUN_0139c324 (Swiss 1. Liga Group):
    // __thiscall void* BuildStageDef(void* thisPtr, char stageId, int16_t* numTeams) -> ret 8
    void* __fastcall SwiGroup_BuildStageDef(void* /*thisPtr*/, void* /*edx*/, char /*stageId*/, int16_t* numTeams) {
        void* mem = Native_FmNew(0xBC);
        if (mem == nullptr) return nullptr;

        void* stageDef = Native_LeagueStageDefCtor(mem);
        if (stageDef != nullptr) {
            uint8_t teamCount = (numTeams != nullptr && *numTeams > 0) ? static_cast<uint8_t>(*numTeams) : 16;
            *reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(stageDef) + 0x0B) = teamCount;
        }
        return stageDef;
    }

    // Virtual slot +0x138 on PTR_FUN_0139c654 (Swiss 1. Liga Parent Container 0x24734):
    // Iterates over the child group array at +0x1C4 (groups at +0x1C8, count at +0x1CC)
    // and loads each group's 16 clubs + stage via 0x00D10490.
    void __fastcall SwiFirstLeague_InitTeams(void* parentPtr, void* /*edx*/) {
        if (parentPtr == nullptr) return;
        uintptr_t base   = reinterpret_cast<uintptr_t>(parentPtr);
        void**    groups = *reinterpret_cast<void***>(base + 0x1C8);
        uint8_t   count  = *reinterpret_cast<uint8_t*>(base + 0x1CC);

        if (groups != nullptr && count <= 8) {
            for (uint8_t i = 0; i < count; ++i) {
                if (groups[i] != nullptr) {
                    Native_SwiLoadGroupTeams(groups[i], 0);
                }
            }
        }
    }

    void PatchSwissVtable(bool enable) {
        uintptr_t initFn     = enable ? reinterpret_cast<uintptr_t>(&SwiFirstLeague_InitTeams) : ORIG_SWI_PARENT_INIT;
        uintptr_t stageDefFn = enable ? reinterpret_cast<uintptr_t>(&SwiGroup_BuildStageDef)   : ORIG_SWI_GROUP_STAGEDEF;

        WriteProtectedBytes(VTABLE_SWI_PARENT_INIT,    &initFn,     sizeof(initFn));
        WriteProtectedBytes(VTABLE_SWI_GROUP_STAGEDEF, &stageDefFn, sizeof(stageDefFn));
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
            MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_SWI_GET_SETTINGS), reinterpret_cast<LPVOID>(&Hooked_SwiGetSettings), reinterpret_cast<LPVOID*>(&Original_SwiGetSettings));
            MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_SWI_FIRST_LEAGUE), reinterpret_cast<LPVOID>(&Hooked_SwiFirstLeague), reinterpret_cast<LPVOID*>(&Original_SwiFirstLeague));
        }
    }

    void RemoveHooks() {
        if (g_Config.EnableSwissFirstLeague) {
            PatchSwissVtable(false);
            PatchSwissMinTeamsBytes(false);
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_SWI_GET_SETTINGS));
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_SWI_FIRST_LEAGUE));
        }
    }
}
