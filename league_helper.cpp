#include "league_helper.h"
#include "config.h"
#include "MinHook.h"
#include <cstdint>

namespace {
    // Shared engine functions (0x00400000 base)
    constexpr uintptr_t ADDR_ADD_PLAYABLE_COMP  = 0x00C3A060; // __thiscall void AddPlayableComp(void* settings, uint32_t uid, int tier, int flags)
    constexpr uintptr_t ADDR_REGISTER_MIN_TEAMS = 0x00BFA6A0; // __thiscall void RegisterMinTeams(void* validator, uint32_t uid, uint32_t parent, int16_t minTeams, int16_t maxTeams, char secondary)

    // Switzerland hooks
    constexpr uintptr_t ADDR_SWI_GET_SETTINGS  = 0x00D0FA70; // __cdecl void* swi_get_settings()
    constexpr uintptr_t ADDR_SWI_GET_MIN_TEAMS = 0x00D0FBE0; // __cdecl void swi_get_minimum_division_teams(void* validator)

    // Germany hooks
    constexpr uintptr_t ADDR_GER_GET_SETTINGS  = 0x00D5DDC0; // __cdecl void* ger_get_settings()
    constexpr uintptr_t ADDR_GER_GET_MIN_TEAMS = 0x00D5DEC0; // __cdecl void ger_get_minimum_division_teams(void* validator)

    using AddPlayableComp_t  = void (__thiscall*)(void* settings, uint32_t uid, int tier, int flags);
    using RegisterMinTeams_t = void (__thiscall*)(void* validator, uint32_t uid, uint32_t parent, int16_t minTeams, int16_t maxTeams, char secondary);
    using GetSettings_t      = void* (__cdecl*)();
    using GetMinTeams_t      = void (__cdecl*)(void* validator);

    auto Native_AddPlayableComp  = reinterpret_cast<AddPlayableComp_t>(ADDR_ADD_PLAYABLE_COMP);
    auto Native_RegisterMinTeams = reinterpret_cast<RegisterMinTeams_t>(ADDR_REGISTER_MIN_TEAMS);

    GetSettings_t Original_SwiGetSettings = nullptr;
    GetMinTeams_t Original_SwiGetMinTeams = nullptr;
    GetSettings_t Original_GerGetSettings = nullptr;
    GetMinTeams_t Original_GerGetMinTeams = nullptr;

    // ========================================================================
    // Switzerland (Tier 3: Swiss First League Groups 1-3)
    // ========================================================================
    void* __cdecl Hooked_SwiGetSettings() {
        void* settings = Original_SwiGetSettings();
        if (settings != nullptr && g_Config.EnableSwissFirstLeague) {
            // flags = 2 marks 0x24734 as a multi-group parent container (matching Regionalliga 0x23E0D)
            Native_AddPlayableComp(settings, 0x24734, 2, 2);
        }
        return settings;
    }

    void __cdecl Hooked_SwiGetMinTeams(void* validator) {
        if (!g_Config.EnableSwissFirstLeague) {
            Original_SwiGetMinTeams(validator);
            return;
        }
        Native_RegisterMinTeams(validator, 0x21AA1, 0, 10, -2, 0);   // Super League
        Native_RegisterMinTeams(validator, 0x21AA2, 0, 18, -2, 0);   // Challenge League
        Native_RegisterMinTeams(validator, 0x575B24, 0, 12, 20, 0);  // First League Group 1
        Native_RegisterMinTeams(validator, 0x575B25, 0, 12, 20, 0);  // First League Group 2
        Native_RegisterMinTeams(validator, 0x575B26, 0, 12, 20, 0);  // First League Group 3
        Native_RegisterMinTeams(validator, 0x21AA3, 0x31E, 30, -1, 0); // Swiss Lower Division (inactive sink)
    }

    // ========================================================================
    // Germany (Tier 4: German Oberliga Regional Divisions)
    // ========================================================================
    void* __cdecl Hooked_GerGetSettings() {
        void* settings = Original_GerGetSettings();
        if (settings != nullptr && g_Config.EnableGermanOberliga) {
            // flags = 2 marks 0x84C2F4 as a multi-group parent container at Tier 4 (index 3)
            Native_AddPlayableComp(settings, 0x84C2F4, 3, 2);
        }
        return settings;
    }

    void __cdecl Hooked_GerGetMinTeams(void* validator) {
        if (!g_Config.EnableGermanOberliga) {
            Original_GerGetMinTeams(validator);
            return;
        }
        Native_RegisterMinTeams(validator, 0x16, 0, 18, -2, 0); // Bundesliga
        Native_RegisterMinTeams(validator, 0x17, 0, 18, -2, 0); // 2. Bundesliga
        Native_RegisterMinTeams(validator, 0x1A, 0, 16, 20, 0); // Regionalliga Nord
        Native_RegisterMinTeams(validator, 0x1B, 0, 16, 20, 0); // Regionalliga Süd

        // Register all Oberliga child UIDs instantiated in FUN_00d5f3a0
        // (FUN_00bfa6a0 automatically skips any UID not present in the active database)
        constexpr uint32_t kOberligaUids[] = {
            0x84C062, 0x84C061, 0x84C063, 0x84C069, 0x84C06A,
            0x84C068, 0x84C067, 0x84C066, 0x84C065, 0x84C064,
            0x84F90A
        };
        for (uint32_t uid : kOberligaUids) {
            Native_RegisterMinTeams(validator, uid, 0, 12, 22, 0);
        }
    }
}

namespace LeagueHelper {
    void InstallHooks() {
        if (g_Config.EnableSwissFirstLeague) {
            MH_CreateHook(
                reinterpret_cast<LPVOID>(ADDR_SWI_GET_SETTINGS),
                reinterpret_cast<LPVOID>(&Hooked_SwiGetSettings),
                reinterpret_cast<LPVOID*>(&Original_SwiGetSettings)
            );
            MH_CreateHook(
                reinterpret_cast<LPVOID>(ADDR_SWI_GET_MIN_TEAMS),
                reinterpret_cast<LPVOID>(&Hooked_SwiGetMinTeams),
                reinterpret_cast<LPVOID*>(&Original_SwiGetMinTeams)
            );
        }

        if (g_Config.EnableGermanOberliga) {
            MH_CreateHook(
                reinterpret_cast<LPVOID>(ADDR_GER_GET_SETTINGS),
                reinterpret_cast<LPVOID>(&Hooked_GerGetSettings),
                reinterpret_cast<LPVOID*>(&Original_GerGetSettings)
            );
            MH_CreateHook(
                reinterpret_cast<LPVOID>(ADDR_GER_GET_MIN_TEAMS),
                reinterpret_cast<LPVOID>(&Hooked_GerGetMinTeams),
                reinterpret_cast<LPVOID*>(&Original_GerGetMinTeams)
            );
        }
    }

    void RemoveHooks() {
        if (g_Config.EnableSwissFirstLeague) {
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_SWI_GET_SETTINGS));
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_SWI_GET_MIN_TEAMS));
        }
        if (g_Config.EnableGermanOberliga) {
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_GER_GET_SETTINGS));
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_GER_GET_MIN_TEAMS));
        }
    }
}
