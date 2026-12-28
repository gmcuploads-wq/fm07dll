#include "league_helper.h"
#include "config.h"
#include "MinHook.h"
#include <cstdint>

namespace {
    constexpr uintptr_t ADDR_SWI_FIRST_LEAGUE_CTOR = 0x00D106E0; // __fastcall void* ctor(void* thisPtr)
    constexpr uintptr_t ADDR_COMP_SET_PLAYABLE     = 0x00C1B440; // __thiscall void SetPlayable(void* thisPtr, uint8_t playable)

    using SwiFirstLeagueCtor_t = void* (__fastcall*)(void* thisPtr);
    using CompSetPlayable_t    = void (__thiscall*)(void* thisPtr, uint8_t playable);

    SwiFirstLeagueCtor_t Original_SwiFirstLeagueCtor = nullptr;
    auto Native_CompSetPlayable = reinterpret_cast<CompSetPlayable_t>(ADDR_COMP_SET_PLAYABLE);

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
                reinterpret_cast<LPVOID>(ADDR_SWI_FIRST_LEAGUE_CTOR),
                reinterpret_cast<LPVOID>(&Hooked_SwiFirstLeagueCtor),
                reinterpret_cast<LPVOID*>(&Original_SwiFirstLeagueCtor)
            );
        }
    }

    void RemoveHooks() {
        if (g_Config.EnableSwissFirstLeague) {
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_SWI_FIRST_LEAGUE_CTOR));
        }
    }
}
