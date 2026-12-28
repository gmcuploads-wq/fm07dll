#include "league_helper.h"
#include "config.h"
#include "MinHook.h"
#include <cstdint>

namespace {
    // Shared engine functions (0x00400000 base)
    constexpr uintptr_t ADDR_ADD_PLAYABLE_COMP  = 0x00C3A060; // __thiscall void AddPlayableComp(void* settings, uint32_t uid, int tier, int flags)
    constexpr uintptr_t ADDR_REGISTER_MIN_TEAMS = 0x00BFA6A0; // __thiscall void RegisterMinTeams(void* validator, uint32_t uid, uint32_t parent, int16_t minTeams, int16_t maxTeams, char secondary)
    constexpr uintptr_t ADDR_SET_CONTAINER_MODE = 0x00DCC010; // __thiscall void SetContainerMode(void* container, uint32_t mode)

    // Switzerland hooks
    constexpr uintptr_t ADDR_SWI_GET_SETTINGS   = 0x00D0FA70; // __cdecl void* swi_get_settings()
    constexpr uintptr_t ADDR_SWI_GET_MIN_TEAMS  = 0x00D0FBE0; // __cdecl void swi_get_minimum_division_teams(void* arg1, void* validator)

    // Germany hooks
    constexpr uintptr_t ADDR_GER_GET_SETTINGS   = 0x00D5DDC0; // __cdecl void* ger_get_settings()
    constexpr uintptr_t ADDR_GER_GET_MIN_TEAMS  = 0x00D5DEC0; // __cdecl void ger_get_minimum_division_teams(void* arg1, void* validator)
    constexpr uintptr_t ADDR_GER_OBERLIGA_CTOR  = 0x00D5F3A0; // __fastcall void* ctor(void* thisPtr)

    using AddPlayableComp_t  = void (__thiscall*)(void* settings, uint32_t uid, int tier, int flags);
    using RegisterMinTeams_t = void (__thiscall*)(void* validator, uint32_t uid, uint32_t parent, int16_t minTeams, int16_t maxTeams, char secondary);
    using SetContainerMode_t = void (__thiscall*)(void* container, uint32_t mode);
    using GetSettings_t      = void* (__cdecl*)();
    using GetMinTeams_t      = void (__cdecl*)(void* arg1, void* validator);
    using OberligaCtor_t     = void* (__fastcall*)(void* thisPtr);

    auto Native_AddPlayableComp  = reinterpret_cast<AddPlayableComp_t>(ADDR_ADD_PLAYABLE_COMP);
    auto Native_RegisterMinTeams = reinterpret_cast<RegisterMinTeams_t>(ADDR_REGISTER_MIN_TEAMS);
    auto Native_SetContainerMode = reinterpret_cast<SetContainerMode_t>(ADDR_SET_CONTAINER_MODE);

    GetSettings_t  Original_SwiGetSettings  = nullptr;
    GetMinTeams_t  Original_SwiGetMinTeams  = nullptr;
    GetSettings_t  Original_GerGetSettings  = nullptr;
    GetMinTeams_t  Original_GerGetMinTeams  = nullptr;
    OberligaCtor_t Original_GerOberligaCtor = nullptr;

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

    void __cdecl Hooked_SwiGetMinTeams(void* arg1, void* validator) {
        if (!g_Config.EnableSwissFirstLeague) {
            Original_SwiGetMinTeams(arg1, validator);
            return;
        }
        Native_RegisterMinTeams(validator, 0x21AA1, 0, 10, -2, 0);     // Super League
        Native_RegisterMinTeams(validator, 0x21AA2, 0, 18, -2, 0);     // Challenge League
        Native_RegisterMinTeams(validator, 0x575B24, 0, 12, 20, 0);    // First League Group 1
        Native_RegisterMinTeams(validator, 0x575B25, 0, 12, 20, 0);    // First League Group 2
        Native_RegisterMinTeams(validator, 0x575B26, 0, 12, 20, 0);    // First League Group 3
        Native_RegisterMinTeams(validator, 0x21AA3, 0x31E, 30, -1, 0); // Swiss Lower Division
    }

    // ========================================================================
    // Germany (Tier 4: German Oberliga Regional Divisions)
    // ========================================================================
    void* __cdecl Hooked_GerGetSettings() {
        void* settings = Original_GerGetSettings();
        if (settings != nullptr && g_Config.EnableGermanOberliga) {
            Native_AddPlayableComp(settings, 0x84C2F4, 3, 2);
        }
        return settings;
    }

    void __cdecl Hooked_GerGetMinTeams(void* arg1, void* validator) {
        if (!g_Config.EnableGermanOberliga) {
            Original_GerGetMinTeams(arg1, validator);
            return;
        }
        Native_RegisterMinTeams(validator, 0x16, 0, 18, -2, 0); // Bundesliga
        Native_RegisterMinTeams(validator, 0x17, 0, 18, -2, 0); // 2. Bundesliga
        Native_RegisterMinTeams(validator, 0x1A, 0, 16, 20, 0); // Regionalliga Nord
        Native_RegisterMinTeams(validator, 0x1B, 0, 16, 20, 0); // Regionalliga Süd

        // Exact 8 Oberliga UIDs verified in vanilla ger_get_minimum_division_teams (0x00D5DEC0)
        constexpr uint32_t kOberligaUids[] = {
            0x84C062, 0x84C061, 0x84C063, 0x84C068,
            0x84C067, 0x84C066, 0x84C065, 0x84C064
        };
        for (uint32_t uid : kOberligaUids) {
            Native_RegisterMinTeams(validator, uid, 0, 12, 22, 0);
        }
    }

    void* __fastcall Hooked_GerOberligaCtor(void* thisPtr) {
        void* obj = Original_GerOberligaCtor(thisPtr);
        if (obj != nullptr && g_Config.EnableGermanOberliga) {
            // Clear the -3 (0xFFFD) disabled flag set on parent & children by FUN_00dcc010(0xfffffffd)
            Native_SetContainerMode(obj, 0xFFFF);
            *reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(obj) + 0x7D) = 3;
        }
        return obj;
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
            MH_CreateHook(
                reinterpret_cast<LPVOID>(ADDR_GER_OBERLIGA_CTOR),
                reinterpret_cast<LPVOID>(&Hooked_GerOberligaCtor),
                reinterpret_cast<LPVOID*>(&Original_GerOberligaCtor)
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
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_GER_OBERLIGA_CTOR));
        }
    }
}
