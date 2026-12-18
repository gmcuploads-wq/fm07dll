#pragma once
#include <cstdint>

namespace MatchAI {
    // Installs MinHook detours for AI substitutions, formation panic-switch blocking,
    // and GK/defensive match rating balance.
    bool InstallHooks();

    // Removes hooks cleanly on DLL unload.
    void RemoveHooks();
}
