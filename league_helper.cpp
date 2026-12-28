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
    constexpr uintptr_t ADDR_SET_CONTAINER_MODE   = 0x00DCC010; // __thiscall void SetContainerMode(void* container, uint32_t mode)

    // Switzerland hooks & vtable addresses
    constexpr uintptr_t ADDR_SWI_GET_SETTINGS     = 0x00D0FA70; // __cdecl void* swi_get_settings()
    constexpr uintptr_t ADDR_SWI_FIRST_LEAGUE     = 0x00D106E0; // __fastcall void* ctor(void* thisPtr)
    constexpr uintptr_t ADDR_SWI_FIRST_GROUP      = 0x00D10190; // __thiscall void* ctor(void* thisPtr, uint32_t uid)
    constexpr uintptr_t ADDR_SWI_LOAD_GROUP_TEAMS = 0x00D10490; // __thiscall uint32_t LoadTeamsAndStage(void* thisPtr, uint32_t stageId)
    constexpr uintptr_t ADDR_SWI_SETUP_STAGE      = 0x00D109D0; // __thiscall void SetupLeagueStage(...)

    // PTR_FUN_0139c324 (Swiss 1. Liga Group vtable) slots:
    constexpr uintptr_t VTABLE_SWI_GROUP_INIT     = 0x0139C45C; // +0x138 (vanilla: 0x00C97020 stub)
    constexpr uintptr_t VTABLE_SWI_GROUP_STAGE    = 0x0139C464; // +0x140 (vanilla: 0x00EB3990 stub)
    constexpr uintptr_t ORIG_SWI_GROUP_INIT       = 0x00C97020;
    constexpr uintptr_t ORIG_SWI_GROUP_STAGE      = 0x00EB3990;

    // Germany hooks
    constexpr uintptr_t ADDR_GER_GET_SETTINGS     = 0x00D5DDC0; // __cdecl void* ger_get_settings()
    constexpr uintptr_t ADDR_GER_OBERLIGA_CTOR    = 0x00D5F3A0; // __fastcall void* ctor(void* thisPtr)
    constexpr uintptr_t ADDR_GER_OBERLIGA_GROUP   = 0x00D5E850; // __thiscall void* ctor(void* thisPtr, uint32_t uid)

    using CompSetPlayable_t   = void (__thiscall*)(void* thisPtr, uint8_t playable);
    using AddPlayableComp_t   = void (__thiscall*)(void* settings, uint32_t uid, int tier, int flags);
    using SetContainerMode_t  = void (__thiscall*)(void* container, uint32_t mode);
    using SwiLoadGroupTeams_t = uint32_t (__thiscall*)(void* thisPtr, uint32_t stageId);
    using GetSettings_t       = void* (__cdecl*)();
    using ContainerCtor_t     = void* (__fastcall*)(void* thisPtr);
    using SubGroupCtor_t      = void* (__thiscall*)(void* thisPtr, uint32_t compUid);

    auto Native_CompSetPlayable   = reinterpret_cast<CompSetPlayable_t>(ADDR_COMP_SET_PLAYABLE);
    auto Native_AddPlayableComp   = reinterpret_cast<AddPlayableComp_t>(ADDR_ADD_PLAYABLE_COMP);
    auto Native_SetContainerMode  = reinterpret_cast<SetContainerMode_t>(ADDR_SET_CONTAINER_MODE);
    auto Native_SwiLoadGroupTeams = reinterpret_cast<SwiLoadGroupTeams_t>(ADDR_SWI_LOAD_GROUP_TEAMS);

    GetSettings_t   Original_SwiGetSettings    = nullptr;
    ContainerCtor_t Original_SwiFirstLeague    = nullptr;
    SubGroupCtor_t  Original_SwiFirstGroup     = nullptr;

    GetSettings_t   Original_GerGetSettings    = nullptr;
    ContainerCtor_t Original_GerOberligaCtor   = nullptr;
    SubGroupCtor_t  Original_GerOberligaGroup  = nullptr;

    void WriteProtectedBytes(uintptr_t addr, const void* src, size_t len) {
        DWORD oldProt = 0;
        if (VirtualProtect(reinterpret_cast<LPVOID>(addr), len, PAGE_EXECUTE_READWRITE, &oldProt)) {
            std::memcpy(reinterpret_cast<void*>(addr), src, len);
            VirtualProtect(reinterpret_cast<LPVOID>(addr), len, oldProt, &oldProt);
            FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<LPCVOID>(addr), len);
        }
    }

    // Virtual slot +0x138 replacement for Swiss 1. Liga Groups (0x575b24..0x575b26)
    void __fastcall SwiGroup_InitTeamsAndStage(void* thisPtr, void* /*edx*/) {
        Native_SwiLoadGroupTeams(thisPtr, 0);
    }

    void PatchSwissVtable(bool enable) {
        uintptr_t initFn  = enable ? reinterpret_cast<uintptr_t>(&SwiGroup_InitTeamsAndStage) : ORIG_SWI_GROUP_INIT;
        uintptr_t stageFn = enable ? ADDR_SWI_SETUP_STAGE : ORIG_SWI_GROUP_STAGE;

        WriteProtectedBytes(VTABLE_SWI_GROUP_INIT,  &initFn,  sizeof(initFn));
        WriteProtectedBytes(VTABLE_SWI_GROUP_STAGE, &stageFn, sizeof(stageFn));
    }

    void PatchSwissMinTeamsBytes(bool enable) {
        // swi_get_minimum_division_teams (0x00D0FBE0):
        // Match playable divisions (0x21aa1 / 0x21aa2):
        //   max_teams = 0xFE (-2: exact team count match, instead of 0xFF = -1 inactive pool)
        //   min_teams = 0x10 (16 teams per group, instead of 0x08)
        //   parent    = 0x00000000 (instead of 0x0000031E inactive nation pool)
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

    void PatchGermanMinTeamsBytes(bool enable) {
        // ger_get_minimum_division_teams (0x00D5DEC0):
        // +0x01 of PUSH imm8 (0x6A 0xFF -> 0x6A 0xFE) for the 8 Oberliga divisions
        constexpr uintptr_t kMaxTeamImmAddrs[8] = {
            0x00D5DF16, 0x00D5DF2C, 0x00D5DF42, 0x00D5DF58,
            0x00D5DF6E, 0x00D5DF84, 0x00D5DF9A, 0x00D5DFB0
        };

        uint8_t maxByte = enable ? 0xFE : 0xFF;
        for (uintptr_t addr : kMaxTeamImmAddrs) {
            WriteProtectedBytes(addr, &maxByte, sizeof(maxByte));
        }
    }

    // ========================================================================
    // Switzerland (Tier 3: Swiss First League Groups 1-3)
    // ========================================================================
    void* __cdecl Hooked_SwiGetSettings() {
        void* settings = Original_SwiGetSettings();
        if (settings != nullptr && g_Config.EnableSwissFirstLeague) {
            Native_AddPlayableComp(settings, 0x24734, 2, 0);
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

    void* __fastcall Hooked_SwiFirstGroup(void* thisPtr, void* /*edx*/, uint32_t compUid) {
        void* obj = Original_SwiFirstGroup(thisPtr, compUid);
        if (obj != nullptr && g_Config.EnableSwissFirstLeague) {
            uintptr_t base = reinterpret_cast<uintptr_t>(obj);
            *reinterpret_cast<uint8_t*>(base + 0x7D) = 1;
            *reinterpret_cast<uint8_t*>(base + 0x84) = 1;
            Native_CompSetPlayable(obj, 1);
        }
        return obj;
    }

    // ========================================================================
    // Germany (Tier 4: German Oberliga Regional Divisions)
    // ========================================================================
    void* __cdecl Hooked_GerGetSettings() {
        void* settings = Original_GerGetSettings();
        if (settings != nullptr && g_Config.EnableGermanOberliga) {
            Native_AddPlayableComp(settings, 0x84C2F4, 3, 0);
        }
        return settings;
    }

    void* __fastcall Hooked_GerOberligaCtor(void* thisPtr) {
        void* obj = Original_GerOberligaCtor(thisPtr);
        if (obj != nullptr && g_Config.EnableGermanOberliga) {
            Native_SetContainerMode(obj, 0xFFFF);
            *reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(obj) + 0x7D) = 3;
            Native_CompSetPlayable(obj, 1);
        }
        return obj;
    }

    void* __fastcall Hooked_GerOberligaGroup(void* thisPtr, void* /*edx*/, uint32_t compUid) {
        void* obj = Original_GerOberligaGroup(thisPtr, compUid);
        if (obj != nullptr && g_Config.EnableGermanOberliga) {
            uintptr_t base = reinterpret_cast<uintptr_t>(obj);
            *reinterpret_cast<uint16_t*>(base + 0xB0) = 0xFFFF;
            *reinterpret_cast<uint8_t*>(base + 0x7D) = 3;
            *reinterpret_cast<uint8_t*>(base + 0x84) = 1;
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
            MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_SWI_FIRST_GROUP),  reinterpret_cast<LPVOID>(&Hooked_SwiFirstGroup),  reinterpret_cast<LPVOID*>(&Original_SwiFirstGroup));
        }

        if (g_Config.EnableGermanOberliga) {
            PatchGermanMinTeamsBytes(true);
            MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_GER_GET_SETTINGS),   reinterpret_cast<LPVOID>(&Hooked_GerGetSettings),   reinterpret_cast<LPVOID*>(&Original_GerGetSettings));
            MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_GER_OBERLIGA_CTOR),  reinterpret_cast<LPVOID>(&Hooked_GerOberligaCtor),  reinterpret_cast<LPVOID*>(&Original_GerOberligaCtor));
            MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_GER_OBERLIGA_GROUP), reinterpret_cast<LPVOID>(&Hooked_GerOberligaGroup), reinterpret_cast<LPVOID*>(&Original_GerOberligaGroup));
        }
    }

    void RemoveHooks() {
        if (g_Config.EnableSwissFirstLeague) {
            PatchSwissVtable(false);
            PatchSwissMinTeamsBytes(false);
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_SWI_GET_SETTINGS));
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_SWI_FIRST_LEAGUE));
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_SWI_FIRST_GROUP));
        }
        if (g_Config.EnableGermanOberliga) {
            PatchGermanMinTeamsBytes(false);
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_GER_GET_SETTINGS));
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_GER_OBERLIGA_CTOR));
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_GER_OBERLIGA_GROUP));
        }
    }
}
