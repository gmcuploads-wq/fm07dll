#pragma once

void InitMediaHelperHooks();
void InitMediaCrashGuard() {
    if (MH_CreateHook((LPVOID)0x008D09B0, &hkBuildMediaNewsPacket, (LPVOID*)&oBuildMediaNewsPacket) == MH_OK) {
        MH_EnableHook((LPVOID)0x008D09B0);
    }
}
