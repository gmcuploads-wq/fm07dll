#include "manager_reputation.h"
#include "config.h"
#include <MinHook.h>
#include <windows.h>
#include <algorithm>
#include <cstdint>

namespace {

    // 0x00984F70: void __thiscall NON_PLAYER::AddCurrentReputation(void* nonPlayerPtr, int16_t delta)
    constexpr uintptr_t ADDR_ADD_CURRENT_REP = 0x00984F70;

    using AddCurrentReputation_t = void(__thiscall*)(void* nonPlayerPtr, int16_t delta);
    AddCurrentReputation_t orig_AddCurrentReputation = nullptr;

    inline bool IsValidPtr(const void* ptr, size_t size = 8) {
        uintptr_t addr = reinterpret_cast<uintptr_t>(ptr);
        return (addr >= 0x00100000 && addr <= 0x7FFEFFFF && size > 0 && addr <= UINTPTR_MAX - size);
    }

    inline bool IsCodePtr(uintptr_t addr) {
        return (addr >= 0x00400000 && addr <= 0x01800000);
    }

    void __fastcall Hook_AddCurrentReputation(void* nonPlayerPtr, void* /*edx*/, int16_t delta) {
        if (!IsValidPtr(nonPlayerPtr, 0x10)) {
            return;
        }

        int16_t* worldRepPtr   = reinterpret_cast<int16_t*>(static_cast<char*>(nonPlayerPtr) + 0x08);
        int16_t* currentRepPtr = reinterpret_cast<int16_t*>(static_cast<char*>(nonPlayerPtr) + 0x0A);
        int16_t* homeRepPtr    = reinterpret_cast<int16_t*>(static_cast<char*>(nonPlayerPtr) + 0x0C);

        int beforeCurrent = *currentRepPtr;
        orig_AddCurrentReputation(nonPlayerPtr, delta);

        if (!g_Config.UnifiedManagerHiring) {
            return;
        }

        uintptr_t* nonPlayerVtable = *reinterpret_cast<uintptr_t**>(nonPlayerPtr);
        if (!IsValidPtr(nonPlayerVtable, 0x104)) {
            return;
        }

        // Resolve PERSON virtual base from NON_PLAYER subobject (matches FUN_00984f70 line 99)
        uintptr_t vbtable = *reinterpret_cast<uintptr_t*>(static_cast<char*>(nonPlayerPtr) + 4);
        if (!IsValidPtr(reinterpret_cast<void*>(vbtable), 8)) {
            return;
        }

        int32_t vbOffset = *reinterpret_cast<int32_t*>(vbtable + 4);
        if (vbOffset < 0 || vbOffset > 0x2000) {
            return;
        }

        void* personBase = static_cast<char*>(nonPlayerPtr) + vbOffset + 4;
        if (!IsValidPtr(personBase, 8)) {
            return;
        }

        uintptr_t* personVtable = *reinterpret_cast<uintptr_t**>(personBase);
        if (!IsValidPtr(personVtable, 0x1E4)) {
            return;
        }

        uintptr_t isHumanFn = personVtable[0x1E0 / 4];
        if (!IsCodePtr(isHumanFn)) {
            return;
        }

        using IsHuman_t = char(__thiscall*)(void*);
        bool isHuman = reinterpret_cast<IsHuman_t>(isHumanFn)(personBase) != 0;

        if (delta > 0) {
            if (isHuman) {
                // 1. Lift the artificial 7999 first-year human cap when a positive gain pushed CurrentRep higher
                int expected = (std::min)(10000, beforeCurrent + static_cast<int>(delta));
                if (*currentRepPtr == 7999 && expected > 7999) {
                    *currentRepPtr = static_cast<int16_t>(expected);
                }

                // 2. Credit career trophies from PERSON_RECORD (+0x124 domestic, +0x125 continental)
                //    NOTE: GetRecord(1) (+0x100) is on nonPlayerPtr's vtable (matches FUN_00984f70 line 61)
                uintptr_t getRecordFn = nonPlayerVtable[0x100 / 4];
                if (IsCodePtr(getRecordFn)) {
                    using GetRecord_t = void*(__thiscall*)(void*, int);
                    void* record = reinterpret_cast<GetRecord_t>(getRecordFn)(nonPlayerPtr, 1);
                    if (IsValidPtr(record, 0x128)) {
                        uint8_t domesticTitles    = *reinterpret_cast<uint8_t*>(static_cast<char*>(record) + 0x124);
                        uint8_t continentalTitles = *reinterpret_cast<uint8_t*>(static_cast<char*>(record) + 0x125);
                        int trophyFloor = (std::min)(9500, 4500 + (domesticTitles * 450) + (continentalTitles * 800));
                        if (*currentRepPtr < trophyFloor) {
                            *currentRepPtr = static_cast<int16_t>(trophyFloor);
                        }
                        if (*homeRepPtr < trophyFloor) {
                            *homeRepPtr = static_cast<int16_t>(trophyFloor);
                        }
                    }
                }
            }

            // 3. Keep WorldReputation progressing realistically alongside domestic/current success for all managers
            int peakLocal = (std::max)(static_cast<int>(*currentRepPtr), static_cast<int>(*homeRepPtr));
            int minWorld  = (peakLocal * 80) / 100;
            if (*worldRepPtr < minWorld) {
                *worldRepPtr = static_cast<int16_t>((std::min)(10000, minWorld));
            }
        }
    }

} // namespace

namespace ManagerReputation {

    void InstallHooks() {
        MH_CreateHook(
            reinterpret_cast<LPVOID>(ADDR_ADD_CURRENT_REP),
            reinterpret_cast<LPVOID>(&Hook_AddCurrentReputation),
            reinterpret_cast<LPVOID*>(&orig_AddCurrentReputation)
        );
    }

    void RemoveHooks() {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_ADD_CURRENT_REP));
        orig_AddCurrentReputation = nullptr;
    }

} // namespace ManagerReputation
