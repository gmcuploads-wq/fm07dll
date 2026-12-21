#include "manager_reputation.h"
#include "config.h"
#include <MinHook.h>
#include <algorithm>
#include <cstdint>

namespace {

    constexpr uintptr_t ADDR_CALC_JOB_SUITABILITY = 0x009BD970;
    constexpr uintptr_t ADDR_ADD_CURRENT_REP      = 0x00984F70;
    constexpr uintptr_t ADDR_IS_MANAGER_ROLE      = 0x00B635B0;

    using CalculateJobSuitabilityScore_t = int(__thiscall*)(void* thisPtr, void* targetClub, uint32_t roleFlags, void* targetNation);
    CalculateJobSuitabilityScore_t orig_CalculateJobSuitabilityScore = nullptr;

    using AddCurrentReputation_t = void(__thiscall*)(void* nonPlayerPtr, int16_t delta);
    AddCurrentReputation_t orig_AddCurrentReputation = nullptr;

    using IsManagerRole_t = char(__cdecl*)(uint32_t roleFlags);
    const auto fn_IsManagerRole = reinterpret_cast<IsManagerRole_t>(ADDR_IS_MANAGER_ROLE);

    int __fastcall Hook_CalculateJobSuitabilityScore(
        void* thisPtr,
        void* /*edx*/,
        void* targetClub,
        uint32_t roleFlags,
        void* targetNation
    ) {
        (void)targetNation;

        int origScore = orig_CalculateJobSuitabilityScore(thisPtr, targetClub, roleFlags, targetNation);
        if (!g_Config.UnifiedManagerHiring || !thisPtr || !targetClub || origScore <= -2000) {
            return origScore;
        }

        // Apply unified evaluation strictly to Managerial roles
        if (!fn_IsManagerRole(roleFlags)) {
            return origScore;
        }

        // Resolve PERSON virtual base: *(int32_t*)(*(uintptr_t*)((char*)thisPtr + 4) + 4) + 4 + (char*)thisPtr
        uintptr_t vbtable = *reinterpret_cast<uintptr_t*>(static_cast<char*>(thisPtr) + 4);
        int32_t vbOffset = *reinterpret_cast<int32_t*>(vbtable + 4);
        void* personBase = static_cast<char*>(thisPtr) + vbOffset + 4;
        uintptr_t* personVtable = *reinterpret_cast<uintptr_t**>(personBase);

        // Read ACTUAL_NON_PLAYER* via PERSON::GetNonPlayer() at vtable + 0x29C
        using GetNonPlayer_t = void*(__thiscall*)(void*);
        void* nonPlayer = reinterpret_cast<GetNonPlayer_t>(personVtable[0x29C / 4])(personBase);
        if (!nonPlayer) {
            return origScore;
        }

        // 1. Read HomeRep (+0x0C), CurrentRep (+0x10), and WorldRep (+0x14) via ACTUAL_NON_PLAYER vtable
        uintptr_t* npVtable = *reinterpret_cast<uintptr_t**>(nonPlayer);
        using GetRep_t = int16_t(__thiscall*)(void*);
        int homeRep    = static_cast<int>(reinterpret_cast<GetRep_t>(npVtable[0x0C / 4])(nonPlayer));
        int currentRep = static_cast<int>(reinterpret_cast<GetRep_t>(npVtable[0x10 / 4])(nonPlayer));
        int worldRep   = static_cast<int>(reinterpret_cast<GetRep_t>(npVtable[0x14 / 4])(nonPlayer));

        // 2. Context-aware reputation (domestic -> HomeRep; foreign -> average of WorldRep and CurrentRep)
        using GetNation_t = void*(__thiscall*)(void*);
        void* personNation = reinterpret_cast<GetNation_t>(personVtable[0xC0 / 4])(personBase);
        void* clubNation   = *reinterpret_cast<void**>(static_cast<char*>(targetClub) + 0x120);
        int contextRep = (personNation != nullptr && personNation == clubNation)
            ? homeRep
            : ((worldRep + currentRep) / 2);

        // 3. Peak Reputation across Home, Current, and World
        int peakRep = (std::max)({ homeRep, currentRep, worldRep });
        int blendedRep = (contextRep * 65 + peakRep * 35) / 100;

        // 4. Career Achievements from PERSON_RECORD (vtable + 0x100(1)) — identical for AI and Human
        using GetRecord_t = void*(__thiscall*)(void*, int);
        void* record = reinterpret_cast<GetRecord_t>(personVtable[0x100 / 4])(personBase, 1);
        int achievementBonus = 0;
        if (record) {
            uint8_t domesticTitles    = *reinterpret_cast<uint8_t*>(static_cast<char*>(record) + 0x124);
            uint8_t continentalTitles = *reinterpret_cast<uint8_t*>(static_cast<char*>(record) + 0x125);
            achievementBonus = (std::min)(2500, (domesticTitles * 300) + (continentalTitles * 550));
        }

        // 5. Unified Suitability Score vs. Target Club Reputation (CLUB + 0x6C)
        int16_t clubRep = *reinterpret_cast<int16_t*>(static_cast<char*>(targetClub) + 0x6C);
        int effectiveStanding = (std::min)(10000, blendedRep + achievementBonus);
        int gap = effectiveStanding - clubRep;

        int unifiedScore = effectiveStanding + (gap < 0 ? (gap * 3) / 4 : gap / 2);

        return (std::max)(-10000, (std::min)(10000, unifiedScore));
    }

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

        // Lift the artificial 7999 first-year human cap when a positive gain pushed CurrentRep higher
        if (delta > 0) {
            int expected = (std::min)(10000, beforeCurrent + static_cast<int>(delta));
            if (*currentRepPtr == 7999 && expected > 7999) {
                *currentRepPtr = static_cast<int16_t>(expected);
            }

            // Keep WorldReputation progressing realistically alongside domestic/current success
            int peakLocal = (std::max)(static_cast<int>(*currentRepPtr), static_cast<int>(*homeRepPtr));
            int minWorld  = (peakLocal * 75) / 100;
            if (*worldRepPtr < minWorld) {
                *worldRepPtr = static_cast<int16_t>((std::min)(10000, minWorld));
            }
        }
    }

} // namespace

namespace ManagerReputation {

    void InstallHooks() {
        MH_CreateHook(
            reinterpret_cast<LPVOID>(ADDR_CALC_JOB_SUITABILITY),
            reinterpret_cast<LPVOID>(&Hook_CalculateJobSuitabilityScore),
            reinterpret_cast<LPVOID*>(&orig_CalculateJobSuitabilityScore)
        );
        MH_CreateHook(
            reinterpret_cast<LPVOID>(ADDR_ADD_CURRENT_REP),
            reinterpret_cast<LPVOID>(&Hook_AddCurrentReputation),
            reinterpret_cast<LPVOID*>(&orig_AddCurrentReputation)
        );
    }

    void RemoveHooks() {
        MH_DisableHook(reinterpret_cast<LPVOID>(ADDR_CALC_JOB_SUITABILITY));
        MH_DisableHook(reinterpret_cast<LPVOID>(ADDR_ADD_CURRENT_REP));
    }

} // namespace ManagerReputation
