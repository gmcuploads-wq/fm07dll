#include "league_helper.h"
#include "config.h"
#include "MinHook.h"
#include <cstdint>

namespace {
    constexpr uintptr_t ADDR_SWI_GET_SETTINGS            = 0x00D0FA70; // __cdecl void* swi_get_settings()
    constexpr uintptr_t ADDR_SWI_FIRST_LEAGUE_CTOR       = 0x00D106E0; // __fastcall void* ctor(void* thisPtr)
    constexpr uintptr_t ADDR_SWI_FIRST_LEAGUE_GROUP_CTOR = 0x00D10190; // __thiscall void* ctor(void* thisPtr, uint32_t uid)
    constexpr uintptr_t ADDR_COMP_SET_PLAYABLE           = 0x00C1B440; // __thiscall void SetPlayable(void* thisPtr, uint8_t playable)
    constexpr uintptr_t ADDR_ADD_PLAYABLE_COMP           = 0x00C3A060; // __thiscall void AddPlayableComp(void* settings, uint32_t uid, int tier, int flags)

    using SwiGetSettings_t           = void* (__cdecl*)();
    using SwiFirstLeagueCtor_t       = void* (__fastcall*)(void* thisPtr);
    using SwiFirstLeagueGroupCtor_t  = void* (__thiscall*)(void* thisPtr, uint32_t compUid);
    using CompSetPlayable_t          = void (__thiscall*)(void* thisPtr, uint8_t playable);
    using AddPlayableComp_t          = void (__thiscall*)(void* settings, uint32_t uid, int tier, int flags);

    SwiGetSettings_t          Original_SwiGetSettings          = nullptr;
    SwiFirstLeagueCtor_t      Original_SwiFirstLeagueCtor      = nullptr;
    SwiFirstLeagueGroupCtor_t Original_SwiFirstLeagueGroupCtor = nullptr;

    auto Native_CompSetPlayable = reinterpret_cast<CompSetPlayable_t>(ADDR_COMP_SET_PLAYABLE);
    auto Native_AddPlayableComp = reinterpret_cast<AddPlayableComp_t>(ADDR_ADD_PLAYABLE_COMP);

    void* __cdecl Hooked_SwiGetSettings() {
        void* settings = Original_SwiGetSettings();
        if (settings != nullptr && g_Config.EnableSwissFirstLeague) {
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

    void* __fastcall Hooked_SwiFirstLeagueGroupCtor(void* thisPtr, void* /*edx*/, uint32_t compUid) {
        void* obj = Original_SwiFirstLeagueGroupCtor(thisPtr, compUid);
        if (obj != nullptr && g_Config.EnableSwissFirstLeague) {
            uintptr_t base = reinterpret_cast<uintptr_t>(obj);
            *reinterpret_cast<uint8_t*>(base + 0x7D) = 1;
            *reinterpret_cast<uint8_t*>(base + 0x84) = 1; // +0x21 in int32* (matches Challenge League & parent)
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
            MH_CreateHook(
                reinterpret_cast<LPVOID>(ADDR_SWI_FIRST_LEAGUE_GROUP_CTOR),
                reinterpret_cast<LPVOID>(&Hooked_SwiFirstLeagueGroupCtor),
                reinterpret_cast<LPVOID*>(&Original_SwiFirstLeagueGroupCtor)
            );
        }
    }

    void RemoveHooks() {
        if (g_Config.EnableSwissFirstLeague) {
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_SWI_GET_SETTINGS));
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_SWI_FIRST_LEAGUE_CTOR));
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_SWI_FIRST_LEAGUE_GROUP_CTOR));
        }
    }
}
