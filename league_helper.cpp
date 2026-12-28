#include "league_helper.h"
#include "config.h"
#include "MinHook.h"
#include <cstdint>

namespace {
    // Shared engine functions (0x00400000 base)
    constexpr uintptr_t ADDR_REGISTER_MIN_TEAMS   = 0x00BFA6A0; // __thiscall void RegisterMinTeams(void* thisPtr, uint32_t uid, uint32_t parent, int16_t minTeams, int16_t maxTeams, char secondary)
    constexpr uintptr_t ADDR_COMP_SET_PLAYABLE    = 0x00C1B440; // __thiscall void SetPlayable(void* thisPtr, uint8_t playable)
    constexpr uintptr_t ADDR_PUSH_COMP_SLOTS      = 0x00C3A030; // __thiscall void PushCompSlots(void* settings, uint8_t count)
    constexpr uintptr_t ADDR_ADD_PLAYABLE_COMP    = 0x00C3A060; // __thiscall void AddPlayableComp(void* settings, uint32_t uid, int tier, int flags)
    constexpr uintptr_t ADDR_SET_CONTAINER_MODE   = 0x00DCC010; // __thiscall void SetContainerMode(void* container, uint32_t mode)

    // Switzerland hooks
    constexpr uintptr_t ADDR_SWI_GET_SETTINGS     = 0x00D0FA70; // __cdecl void* swi_get_settings()
    constexpr uintptr_t ADDR_SWI_FIRST_LEAGUE     = 0x00D106E0; // __fastcall void* ctor(void* thisPtr)
    constexpr uintptr_t ADDR_SWI_FIRST_GROUP      = 0x00D10190; // __thiscall void* ctor(void* thisPtr, uint32_t uid)

    // Germany hooks
    constexpr uintptr_t ADDR_GER_GET_SETTINGS     = 0x00D5DDC0; // __cdecl void* ger_get_settings()
    constexpr uintptr_t ADDR_GER_OBERLIGA_CTOR    = 0x00D5F3A0; // __fastcall void* ctor(void* thisPtr)
    constexpr uintptr_t ADDR_GER_OBERLIGA_GROUP   = 0x00D5E850; // __thiscall void* ctor(void* thisPtr, uint32_t uid)

    using RegisterMinTeams_t  = void (__thiscall*)(void* thisPtr, uint32_t uid, uint32_t parent, int16_t minTeams, int16_t maxTeams, char secondary);
    using CompSetPlayable_t   = void (__thiscall*)(void* thisPtr, uint8_t playable);
    using PushCompSlots_t     = void (__thiscall*)(void* settings, uint8_t count);
    using AddPlayableComp_t   = void (__thiscall*)(void* settings, uint32_t uid, int tier, int flags);
    using SetContainerMode_t  = void (__thiscall*)(void* container, uint32_t mode);
    using GetSettings_t       = void* (__cdecl*)();
    using ContainerCtor_t     = void* (__fastcall*)(void* thisPtr);
    using SubGroupCtor_t      = void* (__thiscall*)(void* thisPtr, uint32_t compUid);

    RegisterMinTeams_t Original_RegisterMinTeams  = nullptr;
    auto Native_CompSetPlayable  = reinterpret_cast<CompSetPlayable_t>(ADDR_COMP_SET_PLAYABLE);
    auto Native_PushCompSlots    = reinterpret_cast<PushCompSlots_t>(ADDR_PUSH_COMP_SLOTS);
    auto Native_AddPlayableComp  = reinterpret_cast<AddPlayableComp_t>(ADDR_ADD_PLAYABLE_COMP);
    auto Native_SetContainerMode = reinterpret_cast<SetContainerMode_t>(ADDR_SET_CONTAINER_MODE);

    GetSettings_t   Original_SwiGetSettings    = nullptr;
    ContainerCtor_t Original_SwiFirstLeague    = nullptr;
    SubGroupCtor_t  Original_SwiFirstGroup     = nullptr;

    GetSettings_t   Original_GerGetSettings    = nullptr;
    ContainerCtor_t Original_GerOberligaCtor   = nullptr;
    SubGroupCtor_t  Original_GerOberligaGroup  = nullptr;

    bool IsTargetSwissGroup(uint32_t uid) {
        return uid == 0x575B24 || uid == 0x575B25 || uid == 0x575B26;
    }

    bool IsTargetGermanOberliga(uint32_t uid) {
        switch (uid) {
            case 0x84C061: case 0x84C062: case 0x84C063: case 0x84C064:
            case 0x84C065: case 0x84C066: case 0x84C067: case 0x84C068:
                return true;
            default:
                return false;
        }
    }

    void __fastcall Hooked_RegisterMinTeams(
        void* thisPtr, void* /*edx*/,
        uint32_t uid, uint32_t parent, int16_t minTeams, int16_t maxTeams, char secondary)
    {
        if (g_Config.EnableSwissFirstLeague && IsTargetSwissGroup(uid)) {
            parent   = 0;
            maxTeams = 20;
        } else if (g_Config.EnableGermanOberliga && IsTargetGermanOberliga(uid)) {
            parent   = 0;
            maxTeams = 22;
        }
        Original_RegisterMinTeams(thisPtr, uid, parent, minTeams, maxTeams, secondary);
    }

    // ========================================================================
    // Switzerland (Tier 3: Swiss First League Groups 1-3)
    // ========================================================================
    void* __cdecl Hooked_SwiGetSettings() {
        void* settings = Original_SwiGetSettings();
        if (settings != nullptr && g_Config.EnableSwissFirstLeague) {
            Native_AddPlayableComp(settings, 0x24734, 2, 2);
            Native_PushCompSlots(settings, 1); // Expand competition slot count from 3 -> 4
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
            Native_AddPlayableComp(settings, 0x84C2F4, 3, 2);
            Native_PushCompSlots(settings, 1); // Expand competition slot count from 6 -> 7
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
        if (g_Config.EnableSwissFirstLeague || g_Config.EnableGermanOberliga) {
            MH_CreateHook(
                reinterpret_cast<LPVOID>(ADDR_REGISTER_MIN_TEAMS),
                reinterpret_cast<LPVOID>(&Hooked_RegisterMinTeams),
                reinterpret_cast<LPVOID*>(&Original_RegisterMinTeams)
            );
        }

        if (g_Config.EnableSwissFirstLeague) {
            MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_SWI_GET_SETTINGS), reinterpret_cast<LPVOID>(&Hooked_SwiGetSettings), reinterpret_cast<LPVOID*>(&Original_SwiGetSettings));
            MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_SWI_FIRST_LEAGUE), reinterpret_cast<LPVOID>(&Hooked_SwiFirstLeague), reinterpret_cast<LPVOID*>(&Original_SwiFirstLeague));
            MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_SWI_FIRST_GROUP),  reinterpret_cast<LPVOID>(&Hooked_SwiFirstGroup),  reinterpret_cast<LPVOID*>(&Original_SwiFirstGroup));
        }

        if (g_Config.EnableGermanOberliga) {
            MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_GER_GET_SETTINGS),   reinterpret_cast<LPVOID>(&Hooked_GerGetSettings),   reinterpret_cast<LPVOID*>(&Original_GerGetSettings));
            MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_GER_OBERLIGA_CTOR),  reinterpret_cast<LPVOID>(&Hooked_GerOberligaCtor),  reinterpret_cast<LPVOID*>(&Original_GerOberligaCtor));
            MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_GER_OBERLIGA_GROUP), reinterpret_cast<LPVOID>(&Hooked_GerOberligaGroup), reinterpret_cast<LPVOID*>(&Original_GerOberligaGroup));
        }
    }

    void RemoveHooks() {
        if (g_Config.EnableSwissFirstLeague || g_Config.EnableGermanOberliga) {
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_REGISTER_MIN_TEAMS));
        }
        if (g_Config.EnableSwissFirstLeague) {
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_SWI_GET_SETTINGS));
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_SWI_FIRST_LEAGUE));
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_SWI_FIRST_GROUP));
        }
        if (g_Config.EnableGermanOberliga) {
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_GER_GET_SETTINGS));
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_GER_OBERLIGA_CTOR));
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_GER_OBERLIGA_GROUP));
        }
    }
}
