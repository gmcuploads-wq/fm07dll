#include "league_helper.h"
#include "config.h"
#include "MinHook.h"
#include <cstdint>

namespace {
    constexpr uintptr_t ADDR_SWI_GET_SETTINGS      = 0x00D0FA70; // __cdecl void* swi_get_settings()
    constexpr uintptr_t ADDR_SWI_FIRST_LEAGUE_CTOR = 0x00D106E0; // __fastcall void* ctor(void* thisPtr)
    constexpr uintptr_t ADDR_COMP_SET_PLAYABLE     = 0x00C1B440; // __thiscall void SetPlayable(void* thisPtr, uint8_t playable)
    constexpr uintptr_t ADDR_ADD_PLAYABLE_COMP     = 0x00C3A060; // __thiscall void AddPlayableComp(void* settings, uint32_t uid, int tier, int flags)

    using SwiGetSettings_t     = void* (__cdecl*)();
    using SwiFirstLeagueCtor_t = void* (__fastcall*)(void* thisPtr);
    using CompSetPlayable_t    = void (__thiscall*)(void* thisPtr, uint8_t playable);
    using AddPlayableComp_t    = void (__thiscall*)(void* settings, uint32_t uid, int tier, int flags);

    SwiGetSettings_t     Original_SwiGetSettings     = nullptr;
    SwiFirstLeagueCtor_t Original_SwiFirstLeagueCtor = nullptr;

    auto Native_CompSetPlayable = reinterpret_cast<CompSetPlayable_t>(ADDR_COMP_SET_PLAYABLE);
    auto Native_AddPlayableComp = reinterpret_cast<AddPlayableComp_t>(ADDR_ADD_PLAYABLE_COMP);

    void* __cdecl Hooked_SwiGetSettings() {
        void* settings = Original_SwiGetSettings();
        if (settings != nullptr && g_Config.EnableSwissFirstLeague) {
            // Register Swiss First League parent container (0x24734) as Tier 3 (index 2)
            Native_AddPlayableComp(settings, 0x24734, 2, 0);
        }
        return settings;
    }

    void* __fastcall Hooked_SwiFirstLeagueCtor(void* thisPtr) {
        void* obj = Original_SwiFirstLeagueCtor(thisPtr);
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
            MH_CreateHook(
                reinterpret_cast<LPVOID>(ADDR_SWI_GET_SETTINGS),
                reinterpret_cast<LPVOID>(&Hooked_SwiGetSettings),
                reinterpret_cast<LPVOID*>(&Original_SwiGetSettings)
            );
            MH_CreateHook(
                reinterpret_cast<LPVOID>(ADDR_SWI_FIRST_LEAGUE_CTOR),
                reinterpret_cast<LPVOID>(&Hooked_SwiFirstLeagueCtor),
                reinterpret_cast<LPVOID*>(&Original_SwiFirstLeagueCtor)
            );
        }
    }

    void RemoveHooks() {
        if (g_Config.EnableSwissFirstLeague) {
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_SWI_GET_SETTINGS));
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_SWI_FIRST_LEAGUE_CTOR));
        }
    }
}
