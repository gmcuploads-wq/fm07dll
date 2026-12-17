#pragma once
#include <windows.h>

namespace StartupProfiler {
    // Call inside DllMain (DLL_PROCESS_ATTACH) right after MH_Initialize()
    void Init();

    // Call inside DllMain (DLL_PROCESS_DETACH)
    void Shutdown();
}
