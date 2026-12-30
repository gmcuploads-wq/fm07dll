#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "match_ai.h"
#include "config.h"
#include "MinHook.h"
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <string>
#include <unordered_map>
#include <intrin.h>
#pragma intrinsic(_ReturnAddress)

namespace MatchAI {

// 100% Ghidra-verified function entry points & exact stack cleanups in fm.exe (0x00400000):
constexpr uintptr_t ADDR_UPDATE_TACTICS         = 0x00A71F70; // __thiscall, 0 stack args
constexpr uintptr_t ADDR_AI_SET_FORMATION       = 0x00A75E00; // __thiscall on MATCH_TEAM*, 0 stack args (RET 0)
constexpr uintptr_t ADDR_EVAL_SUBS              = 0x00A83FB0; // __thiscall on MATCH_TEAM*, 1 stack arg (RET 4)
constexpr uintptr_t ADDR_EVAL_PASS_OPTIONS      = 0x00AB60D0; // __thiscall on MATCH_PLAYER*, 2 stack args (RET 8)
constexpr uintptr_t ADDR_CHECK_OFFSIDE          = 0x00A62450; // __thiscall on BALL*, 8 stack args (RET 0x20)
constexpr uintptr_t ADDR_CONSTRUCT_NON_PLAYER   = 0x00823990; // __fastcall, 0 stack args
constexpr uintptr_t ADDR_ROLL_POTENTIAL_ABILITY = 0x00B73DE0; // __thiscall, 2 stack args (RET 8)
constexpr uintptr_t ADDR_GEN_NEWGEN_PROFILE = 0x00B76AD0; // __thiscall void(void* actualPlayer, int p2, uint32_t p3, void* p4) -> RET 0x0C
constexpr uintptr_t ADDR_GET_YOUTH_SETUP_RATING = 0x00B582C0; // __fastcall, 0 stack args (1..100)

using GenNewgenProfile_t = void(__fastcall*)(void* actualPlayer, void* edx, int p2, uint32_t p3, void* p4);
static GenNewgenProfile_t Original_GenNewgenProfile = nullptr;

// ----------------------------------------------------------------------------
// Pointer Validation & Thread Synchronization
// ----------------------------------------------------------------------------
static inline bool IsValidPtr(uintptr_t ptr, size_t size = 16) {
    if (ptr < 0x00100000 || ptr > 0x7FFEFFFF || size == 0 || ptr > UINTPTR_MAX - size) {
        return false;
    }

    uintptr_t cur = ptr;
    uintptr_t end = ptr + size;
    while (cur < end) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(cur), &mbi, sizeof(mbi)) == 0) {
            return false;
        }
        if (mbi.State != MEM_COMMIT) {
            return false;
        }
        DWORD prot = mbi.Protect & 0xFF;
        bool readable = (prot == PAGE_READONLY || prot == PAGE_READWRITE ||
                         prot == PAGE_WRITECOPY || prot == PAGE_EXECUTE_READ ||
                         prot == PAGE_EXECUTE_READWRITE || prot == PAGE_EXECUTE_WRITECOPY);
        if (!readable) {
            return false;
        }
        uintptr_t regionEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (regionEnd <= cur) {
            return false;
        }
        cur = regionEnd;
    }
    return true;
}

static CRITICAL_SECTION s_Lock;
static bool s_LockInit = false;

struct ScopedLock {
    ScopedLock()  { if (s_LockInit) EnterCriticalSection(&s_Lock); }
    ~ScopedLock() { if (s_LockInit) LeaveCriticalSection(&s_Lock); }
};

// ----------------------------------------------------------------------------
// Fast Human-vs-AI Match Filter (Verified from FUN_00a12630 & FUN_00a62450)
//   MATCH + 0x5F22C = Home MATCH_TEAM*
//   MATCH + 0x5F230 = Away MATCH_TEAM*
//   MATCH_TEAM + 0x970 = Control flags (& 3 != 0 means human/assisted)
// ----------------------------------------------------------------------------
static uintptr_t s_CachedMatchPtr     = 0;
static bool      s_CachedIsHumanMatch = false;

static inline bool IsValidMatchTeam(uintptr_t matchPtr, uintptr_t teamPtr) {
    if (!IsValidPtr(matchPtr, 0x5F238) || !IsValidPtr(teamPtr, 0x974)) {
        return false;
    }
    uintptr_t homeTeam = *reinterpret_cast<uintptr_t*>(matchPtr + 0x5F22C);
    uintptr_t awayTeam = *reinterpret_cast<uintptr_t*>(matchPtr + 0x5F230);
    return (teamPtr == homeTeam || teamPtr == awayTeam);
}

static inline bool IsHumanInvolvedMatch(uintptr_t matchPtr, uintptr_t knownTeamPtr = 0) {
    if (matchPtr == 0) return false;
    if (matchPtr == s_CachedMatchPtr) {
        return s_CachedIsHumanMatch;
    }

    if (!IsValidPtr(matchPtr, 0x5F238)) {
        return false;
    }

    uintptr_t homeTeam = *reinterpret_cast<uintptr_t*>(matchPtr + 0x5F22C);
    uintptr_t awayTeam = *reinterpret_cast<uintptr_t*>(matchPtr + 0x5F230);

    bool homeValid = IsValidPtr(homeTeam, 0x974);
    bool awayValid = IsValidPtr(awayTeam, 0x974);

    bool humanFound = false;
    if (homeValid && ((*reinterpret_cast<uint8_t*>(homeTeam + 0x970)) & 3) != 0) {
        humanFound = true;
    } else if (awayValid && ((*reinterpret_cast<uint8_t*>(awayTeam + 0x970)) & 3) != 0) {
        humanFound = true;
    } else if (knownTeamPtr != 0 &&
               (knownTeamPtr == homeTeam || knownTeamPtr == awayTeam) &&
               IsValidPtr(knownTeamPtr, 0x974) &&
               ((*reinterpret_cast<uint8_t*>(knownTeamPtr + 0x970)) & 3) != 0) {
        humanFound = true;
    }

    // Only cache once both homeTeam and awayTeam are initialized on matchPtr
    if (homeValid && awayValid) {
        s_CachedMatchPtr     = matchPtr;
        s_CachedIsHumanMatch = humanFound;
    }
    return humanFound;
}

// ----------------------------------------------------------------------------
// Per-Match Telemetry & Frozen Base Sliders
// ----------------------------------------------------------------------------
struct MatchCounters {
    uint32_t subCooldownNudges        = 0;
    uint32_t rubberbandCapped         = 0;
    uint32_t squarePassBoosts         = 0;
    uint32_t crossRedirects           = 0;
    uint32_t longShotPasses           = 0;
    uint32_t throughBallBoosts        = 0;
    uint32_t passiveOffsideSuppressed = 0;

    bool HasActivity() const {
        return (subCooldownNudges + rubberbandCapped +
                squarePassBoosts + crossRedirects +
                longShotPasses + throughBallBoosts +
                passiveOffsideSuppressed) > 0;
    }
};

struct BaseSliders {
    int8_t   mentality      = 0;
    int8_t   directness     = 0;
    int8_t   width          = 0;
    int8_t   tempo          = 0;
    int8_t   creative       = 0;
    int8_t   timeWasting    = 0;
    int8_t   pressing       = 0;
    uint8_t  primaryForm    = 0;
    int32_t  formationId    = 0;
    bool     hasPrimaryForm = false;
    int      lastTick       = -1;
    bool     captured       = false;
};


static std::unordered_map<int, MatchCounters> s_MatchTable;
static std::deque<int> s_MatchOrder;
static std::unordered_map<uint64_t, BaseSliders> s_BaseSliders;
static std::unordered_map<uint64_t, int> s_LastSubNudgeTick;
static uint32_t s_RegenStaffSeeded  = 0;
static uint32_t s_NewgenPosBalanced = 0;
static uint32_t s_YouthPABoosted    = 0;
static uint32_t s_RngState          = 0x5F3759DF;

static inline uint32_t NextRand() {
    s_RngState ^= s_RngState << 13;
    s_RngState ^= s_RngState >> 17;
    s_RngState ^= s_RngState << 5;
    return s_RngState;
}

static inline uint64_t MakeTeamKey(int matchPtr, uintptr_t teamPtr) {
    return (static_cast<uint64_t>(static_cast<uint32_t>(matchPtr)) << 32) |
           static_cast<uint64_t>(static_cast<uint32_t>(teamPtr));
}

static std::string GetLogPath() {
    char exePath[MAX_PATH] = { 0 };
    GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    std::string dir(exePath);
    size_t pos = dir.find_last_of("\\/");
    if (pos != std::string::npos) {
        dir = dir.substr(0, pos + 1);
    }
    return dir + "fm07_match_ai.log";
}

static void WriteMatchLine(int matchPtr, const MatchCounters& c) {
    if (!g_Config.DebugLogging || !c.HasActivity()) {
        return;
    }
    FILE* f = nullptr;
    if (fopen_s(&f, GetLogPath().c_str(), "a") == 0 && f) {
        fprintf(f,
            "[Match 0x%08X] Subs=%u | AntiRB=%u | Square=%u | Cross=%u | LongShot=%u | ThruBall=%u | OffsideFix=%u | Staff=%u | PosBal=%u | YouthPA=%u\n",
            static_cast<uint32_t>(matchPtr),
            c.subCooldownNudges,
            c.rubberbandCapped,
            c.squarePassBoosts,
            c.crossRedirects,
            c.longShotPasses,
            c.throughBallBoosts,
            c.passiveOffsideSuppressed,
            s_RegenStaffSeeded,
            s_NewgenPosBalanced,
            s_YouthPABoosted
        );
        fclose(f);
    }
}

// Caller must hold s_Lock
static MatchCounters& GetMatchCountersLocked(int matchPtr) {
    auto it = s_MatchTable.find(matchPtr);
    if (it != s_MatchTable.end()) {
        return it->second;
    }

    if (s_MatchOrder.size() >= 32) {
        int oldestPtr = s_MatchOrder.front();
        s_MatchOrder.pop_front();
        auto oldIt = s_MatchTable.find(oldestPtr);
        if (oldIt != s_MatchTable.end()) {
            WriteMatchLine(oldestPtr, oldIt->second);
            s_MatchTable.erase(oldIt);
        }

        uint32_t oldHi = static_cast<uint32_t>(oldestPtr);
        for (auto bIt = s_BaseSliders.begin(); bIt != s_BaseSliders.end(); ) {
            if (static_cast<uint32_t>(bIt->first >> 32) == oldHi) {
                bIt = s_BaseSliders.erase(bIt);
            } else {
                ++bIt;
            }
        }
        for (auto nIt = s_LastSubNudgeTick.begin(); nIt != s_LastSubNudgeTick.end(); ) {
            if (static_cast<uint32_t>(nIt->first >> 32) == oldHi) {
                nIt = s_LastSubNudgeTick.erase(nIt);
            } else {
                ++nIt;
            }
        }
    }
    s_MatchOrder.push_back(matchPtr);
    return s_MatchTable[matchPtr];
}

// ----------------------------------------------------------------------------
// Helper: Freeze AI Tactical Sliders to Base Pre-Match Values
// ----------------------------------------------------------------------------
static void EnforceFrozenSliders(uintptr_t teamPtr, uintptr_t matchPtr) {
    if (!g_Config.FreezeAITactics) return;
    if (!IsValidPtr(teamPtr, 0xEC0) || !IsValidPtr(matchPtr, 0x653B0)) return;
    if (((*reinterpret_cast<uint8_t*>(teamPtr + 0x970)) & 3) != 0) return;

    int currentTick = *reinterpret_cast<int*>(matchPtr + 0x5F254);

    ScopedLock lock;
    BaseSliders& base = s_BaseSliders[MakeTeamKey(static_cast<int>(matchPtr), teamPtr)];

    if (base.captured && currentTick >= 0 && base.lastTick > currentTick + 240) {
        base.captured = false;
    }
    base.lastTick = currentTick;

    if (!base.captured) {
        base.mentality   = *reinterpret_cast<int8_t*>(teamPtr + 0x986);
        base.directness  = *reinterpret_cast<int8_t*>(teamPtr + 0x987);
        base.width       = *reinterpret_cast<int8_t*>(teamPtr + 0x988);
        base.tempo       = *reinterpret_cast<int8_t*>(teamPtr + 0x989);
        base.creative    = *reinterpret_cast<int8_t*>(teamPtr + 0x98A);
        base.timeWasting = *reinterpret_cast<int8_t*>(teamPtr + 0x98B);
        base.pressing    = *reinterpret_cast<int8_t*>(teamPtr + 0x98C);
        base.captured    = true;

        *reinterpret_cast<int8_t*>(teamPtr + 0xEB7) = base.mentality;
        *reinterpret_cast<int8_t*>(teamPtr + 0xEB9) = base.directness;
        *reinterpret_cast<int8_t*>(teamPtr + 0xEB4) = base.width;
        *reinterpret_cast<int8_t*>(teamPtr + 0xEB8) = base.tempo;
        *reinterpret_cast<int8_t*>(teamPtr + 0xEBA) = base.creative;
        *reinterpret_cast<int8_t*>(teamPtr + 0xEBB) = base.timeWasting;
        *reinterpret_cast<int8_t*>(teamPtr + 0xEB6) = base.pressing;
        return;
    }

    bool restored = false;
    if (*reinterpret_cast<int8_t*>(teamPtr + 0x986) != base.mentality)   { *reinterpret_cast<int8_t*>(teamPtr + 0x986) = base.mentality;   *reinterpret_cast<int8_t*>(teamPtr + 0xEB7) = base.mentality;   restored = true; }
    if (*reinterpret_cast<int8_t*>(teamPtr + 0x987) != base.directness)  { *reinterpret_cast<int8_t*>(teamPtr + 0x987) = base.directness;  *reinterpret_cast<int8_t*>(teamPtr + 0xEB9) = base.directness;  restored = true; }
    if (*reinterpret_cast<int8_t*>(teamPtr + 0x988) != base.width)       { *reinterpret_cast<int8_t*>(teamPtr + 0x988) = base.width;       *reinterpret_cast<int8_t*>(teamPtr + 0xEB4) = base.width;       restored = true; }
    if (*reinterpret_cast<int8_t*>(teamPtr + 0x989) != base.tempo)       { *reinterpret_cast<int8_t*>(teamPtr + 0x989) = base.tempo;       *reinterpret_cast<int8_t*>(teamPtr + 0xEB8) = base.tempo;       restored = true; }
    if (*reinterpret_cast<int8_t*>(teamPtr + 0x98A) != base.creative)    { *reinterpret_cast<int8_t*>(teamPtr + 0x98A) = base.creative;    *reinterpret_cast<int8_t*>(teamPtr + 0xEBA) = base.creative;    restored = true; }
    if (*reinterpret_cast<int8_t*>(teamPtr + 0x98B) != base.timeWasting) { *reinterpret_cast<int8_t*>(teamPtr + 0x98B) = base.timeWasting; *reinterpret_cast<int8_t*>(teamPtr + 0xEBB) = base.timeWasting; restored = true; }
    if (*reinterpret_cast<int8_t*>(teamPtr + 0x98C) != base.pressing)    { *reinterpret_cast<int8_t*>(teamPtr + 0x98C) = base.pressing;    *reinterpret_cast<int8_t*>(teamPtr + 0xEB6) = base.pressing;    restored = true; }

    if (restored) {
        GetMatchCountersLocked(static_cast<int>(matchPtr)).rubberbandCapped++;
    }
}

// ----------------------------------------------------------------------------
// 1. SmartSubstitutions (0x00A83FB0 - __thiscall on MATCH_TEAM*)
//    Verified from FUN_00a83fb0:
//      this + 0x64  = MATCH*
//      this + 0x68  = MATCH_CLUB*
//      this + 0x970 = control flags
//      this + 0xA08 = last sub clock tick (compared against match + 0x5F250)
//      this + 0xF8C = remaining subs
// ----------------------------------------------------------------------------
using EvalSubs_t = void(__thiscall*)(void* matchTeam, uint8_t flags);
static EvalSubs_t Original_EvalSubs = nullptr;
static thread_local uint8_t s_ForcedAIFormSlot = 0;

static void __fastcall Hooked_EvalSubs(void* matchTeam, void* /*edx*/, uint8_t flags) {
    uintptr_t teamPtr = reinterpret_cast<uintptr_t>(matchTeam);
    if (!IsValidPtr(teamPtr, 0xF90)) {
        Original_EvalSubs(matchTeam, flags);
        return;
    }

    uintptr_t matchPtr = *reinterpret_cast<uintptr_t*>(teamPtr + 0x64);
    uintptr_t clubPtr  = *reinterpret_cast<uintptr_t*>(teamPtr + 0x68);

    if (!IsHumanInvolvedMatch(matchPtr, teamPtr)) {
        Original_EvalSubs(matchTeam, flags);
        return;
    }

    bool isAI = (((*reinterpret_cast<uint8_t*>(teamPtr + 0x970)) & 3) == 0);

    if (g_Config.SmartSubstitutions && flags == 0 &&
        IsValidPtr(matchPtr, 0x653B0) && IsValidPtr(clubPtr, 0x708) && isAI) {

        int8_t subsLeft = *reinterpret_cast<int8_t*>(teamPtr + 0xF8C);
        int deadBall    = *reinterpret_cast<int*>(matchPtr + 0x653A0);
        int matchPhase  = *reinterpret_cast<int*>(matchPtr + 0x653A4);
        int minute      = (*reinterpret_cast<int*>(matchPtr + 0x5F254)) / 240;

        if (subsLeft > 0 && deadBall == 0 && matchPhase == 0 && minute >= 46 && minute <= 88) {
            int8_t squadCount = *reinterpret_cast<int8_t*>(clubPtr + 0x701);
            int* squadPlayers = reinterpret_cast<int*>(clubPtr + 0x53C);

            bool hasTiredOutfielder = false;
            for (int i = 0; i < squadCount && i < 18; ++i) {
                uintptr_t pAddr = static_cast<uintptr_t>(squadPlayers[i]);
                if (!IsValidPtr(pAddr, 0xAE0)) continue;

                if (*reinterpret_cast<int8_t*>(pAddr + 0xAD4) != 1) continue;
                if (((*reinterpret_cast<uint8_t*>(pAddr + 0x982)) & 1) != 0) continue;

                int condition = static_cast<int>(*reinterpret_cast<int8_t*>(pAddr + 0x972));
                if ((minute >= 55 && condition < 60) || (minute >= 46 && condition < 50)) {
                    hasTiredOutfielder = true;
                    break;
                }
            }

            if (hasTiredOutfielder) {
                int currentClock = *reinterpret_cast<int*>(matchPtr + 0x5F250);
                int* lastSubClock = reinterpret_cast<int*>(teamPtr + 0xA08);

                ScopedLock lock;
                uint64_t teamKey = MakeTeamKey(static_cast<int>(matchPtr), teamPtr);
                int& lastNudge = s_LastSubNudgeTick[teamKey];

                // Enforce at least 5 match minutes (1200 ticks) between nudges so AI spaces out subs
                if (currentClock - lastNudge >= 1200 && *lastSubClock > 1200) {
                    int minAllowedClock = std::max(1200, currentClock - 3600);
                    int nudgedClock = std::max(minAllowedClock, *lastSubClock - 1800);
                    if (nudgedClock < *lastSubClock) {
                        *lastSubClock = nudgedClock;
                        lastNudge = currentClock;
                        GetMatchCountersLocked(static_cast<int>(matchPtr)).subCooldownNudges++;
                    }
                }
            }
        }
    }

    // Lock AI starting formation across any substitution-triggered tactical recalculation
    uint8_t savedSlot = 0;
    int32_t savedId   = 0;

    if (g_Config.FreezeAITactics && isAI && IsValidPtr(matchPtr, 0x653B0)) {
        bool hasRedCard = (*reinterpret_cast<int8_t*>(teamPtr + 0x974) != 0);
        if (IsValidPtr(clubPtr, 0x708)) {
            int onPitchCount = *reinterpret_cast<int*>(clubPtr + 0x704);
            if (onPitchCount > 0 && onPitchCount < 11) {
                hasRedCard = true;
            }
        }

        if (!hasRedCard) {
            ScopedLock lock;
            BaseSliders& base = s_BaseSliders[MakeTeamKey(static_cast<int>(matchPtr), teamPtr)];
            if (base.hasPrimaryForm) {
                savedSlot = base.primaryForm;
                savedId   = base.formationId;
            }
        }
    }

    uint8_t prevForced = s_ForcedAIFormSlot;
    if (savedSlot != 0) {
        s_ForcedAIFormSlot = savedSlot;
    }

    Original_EvalSubs(matchTeam, flags);

    s_ForcedAIFormSlot = prevForced;

    if (savedSlot != 0 && savedId != 0) {
        *reinterpret_cast<uint8_t*>(teamPtr + 0x969) = savedSlot;
        *reinterpret_cast<uint8_t*>(teamPtr + 0xF74) = savedSlot;
        *reinterpret_cast<int32_t*>(teamPtr + 0xF6C) = savedId;
    }

    EnforceFrozenSliders(teamPtr, matchPtr);
}

// ----------------------------------------------------------------------------
// 2. Freeze AI Tactical Sliders & Block In-Match AI Formation Flips
//    - 0x00A71F70: MATCH_TEAM::update_tactical_instructions
//    - 0x00A75E00: MATCH_TEAM::apply_ai_formation
// ----------------------------------------------------------------------------
using UpdateTactics_t = void(__thiscall*)(void* team);
static UpdateTactics_t Original_UpdateTactics = nullptr;

static void __fastcall Hooked_UpdateTactics(void* team, void* /*edx*/) {
    uintptr_t t = reinterpret_cast<uintptr_t>(team);
    if (!IsValidPtr(t, 0xEC0)) return;
    uintptr_t matchPtr = *reinterpret_cast<uintptr_t*>(t + 0x64);

    if (!IsHumanInvolvedMatch(matchPtr, t)) {
        Original_UpdateTactics(team);
        return;
    }

    if (g_Config.FreezeAITactics && ((*reinterpret_cast<uint8_t*>(t + 0x970)) & 3) == 0) {
        uint8_t savedFlag967 = *reinterpret_cast<uint8_t*>(t + 0x967);
        *reinterpret_cast<uint8_t*>(t + 0x967) = 1;

        Original_UpdateTactics(team);

        *reinterpret_cast<uint8_t*>(t + 0x967) = savedFlag967;
        EnforceFrozenSliders(t, matchPtr);
        return;
    }

    EnforceFrozenSliders(t, matchPtr);
    Original_UpdateTactics(team);
    EnforceFrozenSliders(t, matchPtr);
}

using LoadFormationSlot_t = char(__thiscall*)(void* tacticsObj, uint32_t formSlot, uint32_t matchFlag);
static LoadFormationSlot_t Original_LoadFormationSlot = nullptr;

static char __fastcall Hooked_LoadFormationSlot(void* tacticsObj, void* /*edx*/, uint32_t formSlot, uint32_t matchFlag) {
    if (s_ForcedAIFormSlot != 0) {
        formSlot = static_cast<uint32_t>(s_ForcedAIFormSlot);
    }
    return Original_LoadFormationSlot(tacticsObj, formSlot, matchFlag);
}

// 0x00A75E00: __thiscall on MATCH_TEAM*, 1 stack arg (RET 4)
using AISetFormation_t = void(__thiscall*)(void* team, int param);
static AISetFormation_t Original_AISetFormation = nullptr;

static void __fastcall Hooked_AISetFormation(void* team, void* /*edx*/, int param) {
    uintptr_t t = reinterpret_cast<uintptr_t>(team);
    if (!IsValidPtr(t, 0xF78)) {
        Original_AISetFormation(team, param);
        return;
    }

    uintptr_t matchPtr = *reinterpret_cast<uintptr_t*>(t + 0x64);
    if (!IsHumanInvolvedMatch(matchPtr, t)) {
        Original_AISetFormation(team, param);
        return;
    }

    bool isAI = (((*reinterpret_cast<uint8_t*>(t + 0x970)) & 3) == 0);
    bool matchStarted = IsValidPtr(matchPtr, 0x653B0) &&
                        (*reinterpret_cast<uint8_t*>(matchPtr + 0x5F191) != 0);

    if (!matchStarted) {
        Original_AISetFormation(team, param);
        EnforceFrozenSliders(t, matchPtr);
        return;
    }

    if (g_Config.FreezeAITactics && isAI) {
        bool hasRedCard = (*reinterpret_cast<int8_t*>(t + 0x974) != 0);
        uintptr_t clubPtr = *reinterpret_cast<uintptr_t*>(t + 0x68);
        if (IsValidPtr(clubPtr, 0x708)) {
            int onPitchCount = *reinterpret_cast<int*>(clubPtr + 0x704);
            if (onPitchCount > 0 && onPitchCount < 11) {
                hasRedCard = true;
            }
        }

        if (!hasRedCard) {
            uint8_t savedSlot = 0;
            {
                ScopedLock lock;
                BaseSliders& base = s_BaseSliders[MakeTeamKey(static_cast<int>(matchPtr), t)];
                if (base.hasPrimaryForm) {
                    savedSlot = base.primaryForm;
                }
            }

            if (savedSlot == 0) {
                // First in-match call: let engine run normally and capture its starting slot (+0xF74)
                Original_AISetFormation(team, param);
                EnforceFrozenSliders(t, matchPtr);

                uint8_t activeSlot = *reinterpret_cast<uint8_t*>(t + 0xF74);
                if (activeSlot != 0) {
                    ScopedLock lock;
                    BaseSliders& base = s_BaseSliders[MakeTeamKey(static_cast<int>(matchPtr), t)];
                    base.primaryForm    = activeSlot;
                    base.hasPrimaryForm = true;
                }
                return;
            }

            // Set primary slot (+0x969) BEFORE Original_AISetFormation runs so the engine
            // loads savedSlot AND executes its own UI/injury sync cleanly!
            *reinterpret_cast<uint8_t*>(t + 0x969) = savedSlot;
            uint8_t savedAltA = *reinterpret_cast<uint8_t*>(t + 0x96A);
            uint8_t savedAltB = *reinterpret_cast<uint8_t*>(t + 0x96B);
            uint8_t savedAltC = *reinterpret_cast<uint8_t*>(t + 0x96C);
            *reinterpret_cast<uint8_t*>(t + 0x96A) = 0;
            *reinterpret_cast<uint8_t*>(t + 0x96B) = 0;
            *reinterpret_cast<uint8_t*>(t + 0x96C) = 0;

            Original_AISetFormation(team, param);

            *reinterpret_cast<uint8_t*>(t + 0x96A) = savedAltA;
            *reinterpret_cast<uint8_t*>(t + 0x96B) = savedAltB;
            *reinterpret_cast<uint8_t*>(t + 0x96C) = savedAltC;
            EnforceFrozenSliders(t, matchPtr);
            return;
        }
    }

    Original_AISetFormation(team, param);
    EnforceFrozenSliders(t, matchPtr);
}

// ----------------------------------------------------------------------------
// 3. Open-Play Pass, Cross, Long-Shot Discipline & Through-Ball Vision (0x00AB60D0)
//    Verified from FUN_00ab60d0:
//      MATCH_PLAYER + 0x64  = MATCH*
//      MATCH_PLAYER + 0x68  = own MATCH_TEAM*
//      MATCH_PLAYER + 0x6C  = opponent MATCH_TEAM* (+0x718 = offside line Y)
//      MATCH_PLAYER + 0x70  = own MATCH_CLUB*
//      outBestPass[0x00]    = actionId (0x68 = through-ball, 0x69 = cross)
//      MATCH_PLAYER + 0xF48..0xFA4 = 1..100 attribute scale (1..20 * 5)
// ----------------------------------------------------------------------------
using EvalPassOptions_t = bool(__thiscall*)(void* player, int* outBestPass, uint8_t flags);
static EvalPassOptions_t Original_EvalPassOptions = nullptr;

static inline int GetAerialScore(uintptr_t p) {
    int heading  = *reinterpret_cast<int*>(p + 0xF54);
    int jumping  = *reinterpret_cast<int*>(p + 0xF94);
    int strength = *reinterpret_cast<int*>(p + 0xFA4);
    int offBall  = *reinterpret_cast<int*>(p + 0xF78);
    return heading * 2 + jumping * 2 + strength + offBall;
}

static bool __fastcall Hooked_EvalPassOptions(void* player, void* /*edx*/, int* outBestPass, uint8_t flags) {
    bool foundPass = Original_EvalPassOptions(player, outBestPass, flags);

    uintptr_t p = reinterpret_cast<uintptr_t>(player);
    if (!foundPass || flags != 0 || !IsValidPtr(p, 0x74)) {
        return foundPass;
    }

    uintptr_t matchPtr = *reinterpret_cast<uintptr_t*>(p + 0x64);
    uintptr_t teamPtr  = *reinterpret_cast<uintptr_t*>(p + 0x68);
    if (!IsHumanInvolvedMatch(matchPtr, teamPtr)) {
        return foundPass;
    }

    if (!IsValidPtr(p, 0x1020) || !IsValidPtr(reinterpret_cast<uintptr_t>(outBestPass), 0x40)) {
        return foundPass;
    }

    if (((*reinterpret_cast<uint8_t*>(p + 0x982)) & 1) != 0) return foundPass;
    if (*reinterpret_cast<int8_t*>(p + 0xADD) != 0) return foundPass;

    if (!IsValidPtr(matchPtr, 0x653B0) ||
        *reinterpret_cast<int*>(matchPtr + 0x653A0) != 0 ||
        *reinterpret_cast<int*>(matchPtr + 0x653A4) != 0) {
        return foundPass;
    }

    int actionId        = outBestPass[0x00];
    int passScore       = outBestPass[0x0C];
    uintptr_t targetPtr = static_cast<uintptr_t>(outBestPass[0x0E]);
    if (passScore <= 0 || !IsValidPtr(targetPtr, 0xFB0)) return foundPass;

    int8_t attackDir = *reinterpret_cast<int8_t*>(p + 0x57);
    int px = *reinterpret_cast<int*>(p + 0x44);
    int py = *reinterpret_cast<int*>(p + 0x48);
    int goalCenterX = *reinterpret_cast<int*>(p + 0x80);
    int goalY = (attackDir == 0) ? 0 : *reinterpret_cast<int*>(p + 0x78);

    int distToGoalLine = std::abs(py - goalY);
    int lateralOffset  = std::abs(px - goalCenterX);

    int targetX = outBestPass[0x01];
    int targetY = outBestPass[0x02];
    int targetDistToGoalLine = std::abs(targetY - goalY);
    int targetLateralOffset  = std::abs(targetX - goalCenterX);

    uint32_t addSquare   = 0;
    uint32_t addLongShot = 0;
    uint32_t addThruBall = 0;
    uint32_t addCross    = 0;

    // A. SquarePassPriority
    if (g_Config.SquarePassPriority && distToGoalLine < 180 && lateralOffset > 125) {
        if (targetDistToGoalLine < 200 &&
            targetLateralOffset < 140 &&
            targetLateralOffset + 50 < lateralOffset) {
            int teamwork  = *reinterpret_cast<int*>(p + 0xF7C);
            int decisions = *reinterpret_cast<int*>(p + 0xF64);
            int bonus = 240 + (teamwork + decisions) * 2;
            passScore += bonus;
            outBestPass[0x0C] = passScore;
            addSquare++;
        }
    }

    // B. LongShotDiscipline (proportional boost for viable progressive passes)
    if (g_Config.LongShotDiscipline && distToGoalLine >= 200 && distToGoalLine <= 380 && passScore >= 40) {
        int longShotsAttr   = *reinterpret_cast<int*>(p + 0xF48);
        int longShotsSlider = *reinterpret_cast<int*>(p + 0x1014);
        if (longShotsAttr < 58 && longShotsSlider < 15 &&
            (targetDistToGoalLine + 15 < distToGoalLine || targetDistToGoalLine < 195) &&
            targetLateralOffset < 190) {
            int decisions = *reinterpret_cast<int*>(p + 0xF64);
            int bonus = std::max(120, passScore / 3) + decisions * 2;
            passScore += bonus;
            outBestPass[0x0C] = passScore;
            addLongShot++;
        }
    }

    // C. ThroughBallVision (0x68 = killer through-ball)
    if (g_Config.ThroughBallVision && actionId == 0x68) {
        int creativity = *reinterpret_cast<int*>(p + 0xF60);
        int passing    = *reinterpret_cast<int*>(p + 0xF58);
        int decisions  = *reinterpret_cast<int*>(p + 0xF64);
        int visionSum  = creativity + passing + decisions;
        if (visionSum >= 195 && targetDistToGoalLine + 35 < distToGoalLine) {
            int bonus = 100 + (visionSum - 195) * 3;
            passScore += bonus;
            outBestPass[0x0C] = passScore;
            addThruBall++;
        }
    }

    // D. BetterCrossTargeting (0x69 = open-play cross, verifies onside & unmarked target)
    if (g_Config.BetterCrossTargeting && actionId == 0x69) {
        uintptr_t clubPtr    = *reinterpret_cast<uintptr_t*>(p + 0x70);
        uintptr_t oppTeamPtr = *reinterpret_cast<uintptr_t*>(p + 0x6C);

        if (IsValidPtr(clubPtr, 0x710) && IsValidPtr(oppTeamPtr, 0x720)) {
            int offsideLineY    = *reinterpret_cast<int*>(oppTeamPtr + 0x718);
            uintptr_t oppClub   = *reinterpret_cast<uintptr_t*>(oppTeamPtr + 0x68);
            bool hasOppClub     = IsValidPtr(oppClub, 0x640);
            uint8_t oppCount    = hasOppClub ? *reinterpret_cast<uint8_t*>(oppClub + 0x638) : 0;
            int* oppPlayers     = hasOppClub ? reinterpret_cast<int*>(oppClub + 0x5DC) : nullptr;

            int currentAerial = GetAerialScore(targetPtr);
            int8_t squadCount = *reinterpret_cast<int8_t*>(clubPtr + 0x701);
            int* squadPlayers = reinterpret_cast<int*>(clubPtr + 0x53C);

            for (int i = 0; i < squadCount && i < 18; ++i) {
                uintptr_t tmAddr = static_cast<uintptr_t>(squadPlayers[i]);
                if (!IsValidPtr(tmAddr, 0xFB0) || tmAddr == p || tmAddr == targetPtr) continue;
                if (*reinterpret_cast<int8_t*>(tmAddr + 0xAD4) != 1) continue;
                if (((*reinterpret_cast<uint8_t*>(tmAddr + 0x982)) & 1) != 0) continue;
                if (*reinterpret_cast<int8_t*>(tmAddr + 0xADD) != 0) continue;

                int tx = *reinterpret_cast<int*>(tmAddr + 0x44);
                int ty = *reinterpret_cast<int*>(tmAddr + 0x48);

                // Ensure target teammate is strictly onside
                bool isOnside = (attackDir == 0)
                    ? (ty >= offsideLineY)
                    : (ty <= offsideLineY);
                if (!isOnside) {
                    continue;
                }

                int dx = tx - px;
                int dy = ty - py;
                if (dx * dx + dy * dy > 450 * 450) {
                    continue;
                }

                int tmDistToGoal = std::abs(ty - goalY);
                if (tmDistToGoal < 180 && std::abs(tx - goalCenterX) < 155) {
                    int tmAerial = GetAerialScore(tmAddr);
                    if (tmAerial > currentAerial + 80) {
                        // Verify no opposing defender is tightly marking/blocking within ~3.8m (38 units)
                        bool tightlyMarked = false;
                        for (uint8_t d = 0; d < oppCount && d < 11; ++d) {
                            uintptr_t oppAddr = static_cast<uintptr_t>(oppPlayers[d]);
                            if (!IsValidPtr(oppAddr, 0x50)) continue;
                            int ox = *reinterpret_cast<int*>(oppAddr + 0x44);
                            int oy = *reinterpret_cast<int*>(oppAddr + 0x48);
                            int mdx = ox - tx;
                            int mdy = oy - ty;
                            if (mdx * mdx + mdy * mdy < 38 * 38) {
                                tightlyMarked = true;
                                break;
                            }
                        }
                        if (tightlyMarked) {
                            continue;
                        }

                        // Lead the target slightly toward goal while staying onside
                        int leadY = (attackDir == 0)
                            ? std::max(offsideLineY, ty - 12)
                            : std::min(offsideLineY, ty + 12);

                        outBestPass[0x01] = tx;
                        outBestPass[0x02] = leadY;
                        outBestPass[0x0E] = static_cast<int>(tmAddr);
                        passScore += 140;
                        outBestPass[0x0C] = passScore;
                        targetPtr = tmAddr;
                        currentAerial = tmAerial;
                        addCross++;
                    }
                }
            }
        }
    }

    if ((addSquare + addLongShot + addThruBall + addCross) > 0) {
        ScopedLock lock;
        MatchCounters& stats = GetMatchCountersLocked(static_cast<int>(matchPtr));
        stats.squarePassBoosts  += addSquare;
        stats.longShotPasses    += addLongShot;
        stats.throughBallBoosts += addThruBall;
        stats.crossRedirects    += addCross;
    }

    return foundPass;
}

// ----------------------------------------------------------------------------
// 4. RegenStaffAttributes (0x00823990)
// ----------------------------------------------------------------------------
using ConstructNonPlayer_t = void*(__fastcall*)(void* nonPlayer);
static ConstructNonPlayer_t Original_ConstructNonPlayer = nullptr;

static void* __fastcall Hooked_ConstructNonPlayer(void* nonPlayer) {
    void* res = Original_ConstructNonPlayer(nonPlayer);
    uintptr_t np = reinterpret_cast<uintptr_t>(res);
    if (g_Config.RegenStaffAttributes && IsValidPtr(np, 0x24)) {
        ScopedLock lock;
        bool seededAny = false;
        for (int offset = 0x1C; offset <= 0x23; ++offset) {
            uint8_t* attrPtr = reinterpret_cast<uint8_t*>(np + offset);
            if (*attrPtr == 0) {
                *attrPtr = static_cast<uint8_t>(6 + (NextRand() % 8));
                seededAny = true;
            }
        }
        if (seededAny) {
            s_RegenStaffSeeded++;
        }
    }
    return res;
}

// ----------------------------------------------------------------------------
// 5. YouthAcademyScaling (0x00B73DE0 + 0x00B582C0)
// ----------------------------------------------------------------------------
using RollPotentialAbility_t = uint32_t(__thiscall*)(void* actualPlayer, int club, char role);
using GetYouthSetupRating_t  = int(__fastcall*)(int club);

static RollPotentialAbility_t Original_RollPotentialAbility = nullptr;
static const GetYouthSetupRating_t Native_GetYouthSetupRating =
    reinterpret_cast<GetYouthSetupRating_t>(ADDR_GET_YOUTH_SETUP_RATING);

static uint32_t __fastcall Hooked_RollPotentialAbility(void* actualPlayer, void* /*edx*/, int club, char role) {
    uint32_t ret = Original_RollPotentialAbility(actualPlayer, club, role);

    uintptr_t ap = reinterpret_cast<uintptr_t>(actualPlayer);
    if (!g_Config.YouthAcademyScaling || !IsValidPtr(ap, 0x20) || !IsValidPtr(static_cast<uintptr_t>(club), 0xE8)) {
        return ret;
    }

    int setupRating = Native_GetYouthSetupRating(club);
    if (setupRating >= 75) {
        int16_t* paPtr = reinterpret_cast<int16_t*>(ap + 0x16);
        int16_t  ca    = *reinterpret_cast<int16_t*>(ap + 0x14);
        int16_t  pa    = *paPtr;

        if (pa >= 60 && pa < 200) {
            int maxBonus = 2 + ((setupRating - 75) * 13) / 25;
            ScopedLock lock;
            int bonus = 1 + static_cast<int>(NextRand() % static_cast<uint32_t>(maxBonus));
            int newPA = std::min(200, std::max(static_cast<int>(ca), static_cast<int>(pa) + bonus));
            if (newPA > pa) {
                *paPtr = static_cast<int16_t>(newPA);
                s_YouthPABoosted++;
            }
        }
    }

    return ret;
}

// ----------------------------------------------------------------------------
// 6. NewgenPositionBalance (0x009DA330 - __thiscall(ACTUAL_PLAYER* this, PERSON* person))
//    Verified from FUN_009da330, FUN_00b76ad0, and FUN_00bea790:
//      ECX     = ACTUAL_PLAYER* (0x6C bytes; +0x1C..+0x2A are 15 positions)
//      [ESP+4] = PERSON* (ret 4)
// ----------------------------------------------------------------------------

static void __fastcall Hooked_GenerateNewgenProfile(void* actualPlayer, void* /*edx*/, int p2, uint32_t p3, void* p4) {
    uintptr_t ap = reinterpret_cast<uintptr_t>(actualPlayer);
    int16_t initialCA = 0;
    if (g_Config.NewgenPositionBalance && IsValidPtr(ap, 0x6C)) {
        initialCA = *reinterpret_cast<int16_t*>(ap + 0x14);
    }

    Original_GenNewgenProfile(actualPlayer, nullptr, p2, p3, p4);

    // Real database players (like Bastian Schweinsteiger) already have initialCA > 0.
    // Only rebalance positions for true newgens / youth intake players (initialCA <= 0).
    if (!g_Config.NewgenPositionBalance || initialCA > 0 || !IsValidPtr(ap, 0x6C)) {
        return;
    }

    uint8_t gk = *reinterpret_cast<uint8_t*>(ap + 0x1C);
    if (gk >= 15) {
        return;
    }

    uint8_t* dl  = reinterpret_cast<uint8_t*>(ap + 0x1E);
    uint8_t* dc  = reinterpret_cast<uint8_t*>(ap + 0x1F);
    uint8_t* dr  = reinterpret_cast<uint8_t*>(ap + 0x20);
    uint8_t* ml  = reinterpret_cast<uint8_t*>(ap + 0x22);
    uint8_t* mr  = reinterpret_cast<uint8_t*>(ap + 0x24);
    uint8_t* aml = reinterpret_cast<uint8_t*>(ap + 0x25);
    uint8_t* amr = reinterpret_cast<uint8_t*>(ap + 0x27);
    uint8_t* st  = reinterpret_cast<uint8_t*>(ap + 0x28);
    uint8_t* wbl = reinterpret_cast<uint8_t*>(ap + 0x29);
    uint8_t* wbr = reinterpret_cast<uint8_t*>(ap + 0x2A);

    ScopedLock lock;
    bool modified = false;

    // 1. Fix vanilla FUN_00bea790 bug: Striker templates with ST >= 15 + DR/DL >= 14
    if (*st >= 15 && (*dr >= 14 || *wbr >= 14 || *dl >= 14 || *wbl >= 14)) {
        uint8_t bestFb = std::max({ *dl, *dr, *wbl, *wbr });
        if (*st > bestFb || (*st == bestFb && (NextRand() % 100) < 90)) {
            if (*dl >= 12)  *dl  = static_cast<uint8_t>(1 + (NextRand() % 5));
            if (*dr >= 12)  *dr  = static_cast<uint8_t>(1 + (NextRand() % 5));
            if (*wbl >= 12) *wbl = static_cast<uint8_t>(1 + (NextRand() % 5));
            if (*wbr >= 12) *wbr = static_cast<uint8_t>(1 + (NextRand() % 5));
        } else {
            *st = static_cast<uint8_t>(1 + (NextRand() % 5));
        }
        modified = true;
    }

    // 2. Natural fullbacks (18+) gain wingback familiarity on their primary side
    if (*dl >= 18 && *dl >= *dr && *wbl < 14) {
        *wbl = static_cast<uint8_t>(14 + (NextRand() % 5));
        modified = true;
    } else if (*dr >= 18 && *dr > *dl && *wbr < 14) {
        *wbr = static_cast<uint8_t>(14 + (NextRand() % 5));
        modified = true;
    }

    // 3. Convert only 8% of pure ML/MR wide midfielders (not AML/AMR) into fullbacks
    if (*ml >= 16 && *aml < 14 && *dl < 12 && *wbl < 12 && (NextRand() % 100) < 8) {
        *dl  = 20;
        *wbl = static_cast<uint8_t>(15 + (NextRand() % 4));
        *ml  = static_cast<uint8_t>(12 + (NextRand() % 3));
        if (*st >= 12) *st = static_cast<uint8_t>(1 + (NextRand() % 5));
        modified = true;
    } else if (*mr >= 16 && *amr < 14 && *dr < 12 && *wbr < 12 && (NextRand() % 100) < 8) {
        *dr  = 20;
        *wbr = static_cast<uint8_t>(15 + (NextRand() % 4));
        *mr  = static_cast<uint8_t>(12 + (NextRand() % 3));
        if (*st >= 12) *st = static_cast<uint8_t>(1 + (NextRand() % 5));
        modified = true;
    } else if (*dc == 20 && *dl < 10 && *dr < 10 && (NextRand() % 100) < 10) {
        if ((NextRand() & 1) == 0) {
            *dl  = static_cast<uint8_t>(15 + (NextRand() % 4));
            *wbl = std::max(*wbl, static_cast<uint8_t>(12));
        } else {
            *dr  = static_cast<uint8_t>(15 + (NextRand() % 4));
            *wbr = std::max(*wbr, static_cast<uint8_t>(12));
        }
        modified = true;
    }

    if (modified) {
        s_NewgenPosBalanced++;
    }
}

// ----------------------------------------------------------------------------
// 7. FixPassiveOffside (0x00A62450 - __thiscall on BALL*, 8 stack args, RET 0x20)
// ----------------------------------------------------------------------------
using CheckOffside_t = void*(__thiscall*)(
    void* ball,
    void* team,
    void* passer,
    void* targetPlayer,
    char p5,
    uintptr_t trajectory,
    char p7,
    uint32_t* outFlags,
    int* p9
);
static CheckOffside_t Original_CheckOffside = nullptr;

static void* __fastcall Hooked_CheckOffside(
    void* ball,
    void* /*edx*/,
    void* team,
    void* passer,
    void* targetPlayer,
    char p5,
    uintptr_t trajectory,
    char p7,
    uint32_t* outFlags,
    int* p9
) {
    void* offsidePlayer = Original_CheckOffside(
        ball, team, passer, targetPlayer, p5, trajectory, p7, outFlags, p9
    );

    if (!g_Config.FixPassiveOffside || offsidePlayer == nullptr ||
        targetPlayer == nullptr || offsidePlayer == targetPlayer) {
        return offsidePlayer;
    }

    uintptr_t ballPtr = reinterpret_cast<uintptr_t>(ball);
    uintptr_t teamPtr = reinterpret_cast<uintptr_t>(team);
    uintptr_t offPtr  = reinterpret_cast<uintptr_t>(offsidePlayer);

    if (!IsValidPtr(ballPtr, 0x68) || !IsValidPtr(offPtr, 0x88)) {
        return offsidePlayer;
    }

    uintptr_t matchPtr = *reinterpret_cast<uintptr_t*>(ballPtr + 0x64);
    if (!IsValidPtr(matchPtr, 0x653B0)) {
        return offsidePlayer;
    }

    // Only suppress passive offside during live open play (deadBall == 0 && matchPhase == 0)
    if (*reinterpret_cast<int*>(matchPtr + 0x653A0) != 0 ||
        *reinterpret_cast<int*>(matchPtr + 0x653A4) != 0) {
        return offsidePlayer;
    }

    // Ensure 'ball' is the actual match ball and 'team' is one of the two MATCH_TEAM* instances
    if (ballPtr != *reinterpret_cast<uintptr_t*>(matchPtr + 0x5F21C) ||
        !IsValidMatchTeam(matchPtr, teamPtr)) {
        return offsidePlayer;
    }

    if (!IsHumanInvolvedMatch(matchPtr, teamPtr)) {
        return offsidePlayer;
    }

    int ox = *reinterpret_cast<int*>(offPtr + 0x44);
    int oy = *reinterpret_cast<int*>(offPtr + 0x48);

    // Distance from offside player to current ball position (95 units ~= 9.5m)
    int bx = *reinterpret_cast<int*>(ballPtr + 0x44);
    int by = *reinterpret_cast<int*>(ballPtr + 0x48);
    int dxBall = ox - bx;
    int dyBall = oy - by;
    if (dxBall * dxBall + dyBall * dyBall <= 95 * 95) {
        return offsidePlayer;
    }

    // Distance from offside player to pass/shot destination if trajectory is active,
    // or to intended pass recipient when called at kick moment (trajectory == 0)
    if (trajectory != 0 && IsValidPtr(trajectory, 0x40)) {
        int tx = *reinterpret_cast<int*>(trajectory + 0x34);
        int ty = *reinterpret_cast<int*>(trajectory + 0x38);
        int dxDest = ox - tx;
        int dyDest = oy - ty;
        if (dxDest * dxDest + dyDest * dyDest <= 95 * 95) {
            return offsidePlayer;
        }
    } else {
        uintptr_t recvPtr = reinterpret_cast<uintptr_t>(targetPlayer);
        if (IsValidPtr(recvPtr, 0x50)) {
            int rx = *reinterpret_cast<int*>(recvPtr + 0x44);
            int ry = *reinterpret_cast<int*>(recvPtr + 0x48);
            int dxRecv = ox - rx;
            int dyRecv = oy - ry;
            if (dxRecv * dxRecv + dyRecv * dyRecv <= 95 * 95) {
                return offsidePlayer;
            }
        }
    }

    // Keep offside call if player is directly interfering in the 6-yard box near the goal
    int goalCenterX = *reinterpret_cast<int*>(offPtr + 0x80);
    int goalY = (*reinterpret_cast<int8_t*>(offPtr + 0x57) == 0)
        ? 0
        : *reinterpret_cast<int*>(offPtr + 0x78);
    if (std::abs(ox - goalCenterX) < 60 && std::abs(oy - goalY) < 55) {
        return offsidePlayer;
    }

    if (outFlags != nullptr && IsValidPtr(reinterpret_cast<uintptr_t>(outFlags), 4)) {
        *outFlags = 0;
    }

    ScopedLock lock;
    GetMatchCountersLocked(static_cast<int>(matchPtr)).passiveOffsideSuppressed++;
    return nullptr;
}

// Helper: shifts up to `maxShift` internal points (1..100 scale) from `src` to `dst`
// while keeping both within realistic bounds [15..95].
static inline void ShiftAttrPoints(uint8_t* src, uint8_t* dst, int maxShift) {
    if (*src <= 20 || *dst >= 90) return;
    int give = std::min({ maxShift, static_cast<int>(*src) - 15, 95 - static_cast<int>(*dst) });
    if (give > 0) {
        *src = static_cast<uint8_t>(*src - give);
        *dst = static_cast<uint8_t>(*dst + give);
    }
}

// ----------------------------------------------------------------------------
// 8. SavegamePositionCleanup (0x00C06930 - __thiscall(PLAYER* this, SI_Stream* stream))
//    Runs when loading a player from a savegame (.fm).
//    Cleans up existing DR/DL + ST hybrids and rebalances their 1..100 attributes.
// ----------------------------------------------------------------------------
static void* Original_LoadPlayer = nullptr;

static void __cdecl PostLoadPlayer(void* playerPtr, uint32_t loadResult) {
    if ((loadResult & 0xFF) == 0 || !g_Config.NewgenPositionBalance) {
        return;
    }

    uintptr_t ap = reinterpret_cast<uintptr_t>(playerPtr);
    if (!IsValidPtr(ap, 0x6C)) {
        return;
    }

    // Verify vtable
    uintptr_t vtable = *reinterpret_cast<uintptr_t*>(ap);
    if (vtable < 0x00400000 || vtable > 0x01800000) {
        return;
    }

    uint8_t gk = *reinterpret_cast<uint8_t*>(ap + 0x1C);
    if (gk >= 15) {
        return;
    }

    uint8_t* dl  = reinterpret_cast<uint8_t*>(ap + 0x1E);
    uint8_t* dr  = reinterpret_cast<uint8_t*>(ap + 0x20);
    uint8_t* st  = reinterpret_cast<uint8_t*>(ap + 0x28);
    uint8_t* wbl = reinterpret_cast<uint8_t*>(ap + 0x29);
    uint8_t* wbr = reinterpret_cast<uint8_t*>(ap + 0x2A);

    // Only target players with both Striker (15+) and Fullback/Wingback (14+)
    if (*st < 15 || (*dr < 14 && *wbr < 14 && *dl < 14 && *wbl < 14)) {
        return;
    }

    // Internal attributes at ap + 0x1C + offset are stored on 1..100 scale!
    // Map offsets from section 3 are relative to the attribute block (ap + 0x1C? Check +0x00 vs +0x1C):
    // In FUN_009da330, the 0x4F array starts at ap + 0x1C:
    //   +0x1C..+0x2A = 15 positions (indices 0..14)
    //   +0x2B..+0x6A = 64 attributes (indices 15..78)
    // Note: Crossing (+0x19 in map) = ap + 0x2B? Verify exact attribute offset before shifting!

    ScopedLock lock;
    uint8_t bestFb = std::max({ *dl, *dr, *wbl, *wbr });

    if (*st > bestFb || (*st == bestFb && (NextRand() % 100) < 80)) {
        // Keep as Striker: strip unnatural fullback/wingback ratings
        if (*dl >= 12)  *dl  = static_cast<uint8_t>(1 + (NextRand() % 5));
        if (*dr >= 12)  *dr  = static_cast<uint8_t>(1 + (NextRand() % 5));
        if (*wbl >= 12) *wbl = static_cast<uint8_t>(1 + (NextRand() % 5));
        if (*wbr >= 12) *wbr = static_cast<uint8_t>(1 + (NextRand() % 5));
    } else {
        // Keep as Fullback/Wingback: strip Striker rating
        *st = static_cast<uint8_t>(1 + (NextRand() % 5));
        if (*dl >= 18 && *wbl < 14) *wbl = static_cast<uint8_t>(14 + (NextRand() % 5));
        if (*dr >= 18 && *wbr < 14) *wbr = static_cast<uint8_t>(14 + (NextRand() % 5));
    }
}

static void __declspec(naked) Hooked_LoadPlayer() {
    __asm {
        // Save ECX (this = PLAYER*) across Original_LoadPlayer(stream) [__thiscall, ret 4]
        push ecx
        push dword ptr [esp + 8]     // arg1: SI_Stream* stream
        call Original_LoadPlayer     // cleans 4 bytes, returns bool in EAX
        pop  ecx                     // restore PLAYER* this

        pushfd
        push eax
        push ecx
        push edx
        push eax                     // arg2: loadResult
        push ecx                     // arg1: playerPtr
        call PostLoadPlayer
        add  esp, 8
        pop  edx
        pop  ecx
        pop  eax
        popfd
        ret  4
    }
}

constexpr uintptr_t ADDR_LOAD_PLAYER = 0x00C06930;
constexpr uintptr_t ADDR_LOAD_FORMATION_SLOT = 0x0084E370;

// ----------------------------------------------------------------------------
// Hook Registration
// ----------------------------------------------------------------------------
void InstallHooks() {
    if (!s_LockInit) {
        InitializeCriticalSection(&s_Lock);
        s_LockInit = true;
        s_RngState ^= GetTickCount() ^ (GetCurrentProcessId() << 16);
        if (s_RngState == 0) s_RngState = 0x5F3759DF;
    }

    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_UPDATE_TACTICS),
        reinterpret_cast<LPVOID>(&Hooked_UpdateTactics),
        reinterpret_cast<LPVOID*>(&Original_UpdateTactics)
    );
    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_AI_SET_FORMATION),
        reinterpret_cast<LPVOID>(&Hooked_AISetFormation),
        reinterpret_cast<LPVOID*>(&Original_AISetFormation)
    );
    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_EVAL_SUBS),
        reinterpret_cast<LPVOID>(&Hooked_EvalSubs),
        reinterpret_cast<LPVOID*>(&Original_EvalSubs)
    );
    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_EVAL_PASS_OPTIONS),
        reinterpret_cast<LPVOID>(&Hooked_EvalPassOptions),
        reinterpret_cast<LPVOID*>(&Original_EvalPassOptions)
    );
    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_CHECK_OFFSIDE),
        reinterpret_cast<LPVOID>(&Hooked_CheckOffside),
        reinterpret_cast<LPVOID*>(&Original_CheckOffside)
    );
    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_CONSTRUCT_NON_PLAYER),
        reinterpret_cast<LPVOID>(&Hooked_ConstructNonPlayer),
        reinterpret_cast<LPVOID*>(&Original_ConstructNonPlayer)
    );
    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_ROLL_POTENTIAL_ABILITY),
        reinterpret_cast<LPVOID>(&Hooked_RollPotentialAbility),
        reinterpret_cast<LPVOID*>(&Original_RollPotentialAbility)
    );
    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_GEN_NEWGEN_PROFILE),
        reinterpret_cast<LPVOID>(&Hooked_GenerateNewgenProfile),
        reinterpret_cast<LPVOID*>(&Original_GenNewgenProfile)
    );
    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_LOAD_PLAYER),
        reinterpret_cast<LPVOID>(&Hooked_LoadPlayer),
        reinterpret_cast<LPVOID*>(&Original_LoadPlayer)
    );
    MH_CreateHook(
    reinterpret_cast<LPVOID>(ADDR_LOAD_FORMATION_SLOT),
    reinterpret_cast<LPVOID>(&Hooked_LoadFormationSlot),
    reinterpret_cast<LPVOID*>(&Original_LoadFormationSlot)
    );
}

void RemoveHooks() {
    if (Original_UpdateTactics) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_UPDATE_TACTICS));
        Original_UpdateTactics = nullptr;
    }
    if (Original_AISetFormation) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_AI_SET_FORMATION));
        Original_AISetFormation = nullptr;
    }
    if (Original_EvalSubs) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_EVAL_SUBS));
        Original_EvalSubs = nullptr;
    }
    if (Original_EvalPassOptions) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_EVAL_PASS_OPTIONS));
        Original_EvalPassOptions = nullptr;
    }
    if (Original_CheckOffside) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_CHECK_OFFSIDE));
        Original_CheckOffside = nullptr;
    }
    if (Original_ConstructNonPlayer) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_CONSTRUCT_NON_PLAYER));
        Original_ConstructNonPlayer = nullptr;
    }
    if (Original_RollPotentialAbility) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_ROLL_POTENTIAL_ABILITY));
        Original_RollPotentialAbility = nullptr;
    }
    if (Original_GenNewgenProfile) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_GEN_NEWGEN_PROFILE));
        Original_GenNewgenProfile = nullptr;
    }
    if (Original_LoadPlayer) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_LOAD_PLAYER));
        Original_LoadPlayer = nullptr;
    }
    if (Original_LoadFormationSlot) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_LOAD_FORMATION_SLOT));
        Original_LoadFormationSlot = nullptr;
    }

    s_CachedMatchPtr     = 0;
    s_CachedIsHumanMatch = false;

    if (s_LockInit) {
        EnterCriticalSection(&s_Lock);
        for (int matchPtr : s_MatchOrder) {
            auto it = s_MatchTable.find(matchPtr);
            if (it != s_MatchTable.end()) {
                WriteMatchLine(matchPtr, it->second);
            }
        }
        s_MatchTable.clear();
        s_MatchOrder.clear();
        s_BaseSliders.clear();
        s_LastSubNudgeTick.clear();
        LeaveCriticalSection(&s_Lock);
        DeleteCriticalSection(&s_Lock);
        s_LockInit = false;
    }
}

} // namespace MatchAI
