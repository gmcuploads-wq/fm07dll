#include "manager_reputation.h"
#include "config.h"
#include <MinHook.h>
#include <algorithm>
#include <cstdint>

namespace {

    // 0x00984F70: void __thiscall NON_PLAYER::AddCurrentReputation(void* nonPlayerPtr, int16_t delta)
    // Standard __thiscall (ECX = nonPlayerPtr, [ESP+4] = int16_t delta) — verified LTCG-safe
    constexpr uintptr_t ADDR_ADD_CURRENT_REP = 0x00984F70;

    using AddCurrentReputation_t = void(__thiscall*)(void* nonPlayerPtr, int16_t delta);
    AddCurrentReputation_t orig_AddCurrentReputation = nullptr;

    void __fastcall Hook_AddCurrentReputation(void* nonPlayerPtr, void* /*edx*/, int16_t delta) {
        if (!nonPlayerPtr) {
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

        // Resolve PERSON virtual base from NON_PLAYER subobject to check IsHuman()
        uintptr_t vbtable = *reinterpret_cast<uintptr_t*>(static_cast<char*>(nonPlayerPtr) + 4);
        int32_t vbOffset = *reinterpret_cast<int32_t*>(vbtable + 4);
        void* personBase = static_cast<char*>(nonPlayerPtr) + vbOffset + 4;
        uintptr_t* personVtable = *reinterpret_cast<uintptr_t**>(personBase);

        using IsHuman_t = char(__thiscall*)(void*);
        bool isHuman = reinterpret_cast<IsHuman_t>(personVtable[0x1E0 / 4])(personBase) != 0;

        if (delta > 0) {
            // 1. Lift the artificial 7999 first-year human cap when a positive gain pushed CurrentRep higher
            if (isHuman) {
                int expected = (std::min)(10000, beforeCurrent + static_cast<int>(delta));
                if (*currentRepPtr == 7999 && expected > 7999) {
                    *currentRepPtr = static_cast<int16_t>(expected);
                }

                // Credit career trophies from PERSON_RECORD (+0x124 domestic, +0x125 continental)
                // to compensate for human managers having CA = 0 in 0x009BD970
                using GetRecord_t = void*(__thiscall*)(void*, int);
                void* record = reinterpret_cast<GetRecord_t>(personVtable[0x100 / 4])(personBase, 1);
                if (record) {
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

            // 2. Keep WorldReputation progressing realistically alongside domestic/current success for all managers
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
        MH_DisableHook(reinterpret_cast<LPVOID>(ADDR_ADD_CURRENT_REP));
    }

} // namespace ManagerReputation
