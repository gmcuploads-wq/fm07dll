#include "match_ai.h"
#include "config.h"
#include "MinHook.h"
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <string>
#include <unordered_map>

namespace MatchAI {

// 100% Ghidra-verified function entry points & exact stack cleanups in fm.exe (0x00400000):
constexpr uintptr_t ADDR_UPDATE_TACTICS       = 0x00A71F70; // __thiscall, 0 stack args
constexpr uintptr_t ADDR_TACTICAL_SHIFT       = 0x00A6B3C0; // __thiscall, 1 stack arg (RET 4)
constexpr uintptr_t ADDR_EVAL_SUBS            = 0x00A83FB0; // __thiscall, 1 stack arg (RET 4)
constexpr uintptr_t ADDR_EVAL_PASS_OPTIONS    = 0x00AB60D0; // __thiscall, 2 stack args (RET 8)
constexpr uintptr_t ADDR_CONSTRUCT_NON_PLAYER = 0x00823990; // __fastcall, 0 stack args

// ----------------------------------------------------------------------------
// Pointer Validation & Thread Synchronization
// ----------------------------------------------------------------------------
static inline bool IsValidPtr(uintptr_t ptr) {
    return ptr > 0x00010000 && ptr != static_cast<uintptr_t>(-1);
}

static CRITICAL_SECTION s_Lock;
static bool s_LockInit = false;

struct ScopedLock {
    ScopedLock()  { if (s_LockInit) EnterCriticalSection(&s_Lock); }
    ~ScopedLock() { if (s_LockInit) LeaveCriticalSection(&s_Lock); }
};

// ----------------------------------------------------------------------------
// Per-Match Telemetry & Frozen Base Sliders
// ----------------------------------------------------------------------------
struct MatchCounters {
    uint32_t subCooldownNudges = 0;
    uint32_t rubberbandCapped  = 0;
    uint32_t squarePassBoosts  = 0;
    uint32_t crossRedirects    = 0;
    uint32_t longShotPasses    = 0;
    uint32_t throughBallBoosts = 0;

    bool HasActivity() const {
        return (subCooldownNudges + rubberbandCapped +
                squarePassBoosts + crossRedirects +
                longShotPasses + throughBallBoosts) > 0;
    }
};

struct BaseSliders {
    int8_t mentality   = 0;
    int8_t directness  = 0;
    int8_t width       = 0;
    int8_t tempo       = 0;
    int8_t creative    = 0;
    int8_t timeWasting = 0;
    int8_t pressing    = 0;
    bool   captured    = false;
};

static std::unordered_map<int, MatchCounters> s_MatchTable;
static std::deque<int> s_MatchOrder;
static std::unordered_map<uint64_t, BaseSliders> s_BaseSliders;
static uint32_t s_RegenStaffSeeded = 0;
static uint32_t s_RngState = 0x5F3759DF;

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
            "[Match 0x%08X] Subs=%u | AntiRB=%u | Square=%u | Cross=%u | LongShot=%u | ThruBall=%u | Staff=%u\n",
            static_cast<uint32_t>(matchPtr),
            c.subCooldownNudges,
            c.rubberbandCapped,
            c.squarePassBoosts,
            c.crossRedirects,
            c.longShotPasses,
            c.throughBallBoosts,
            s_RegenStaffSeeded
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

    if (s_MatchOrder.size() >= 3) {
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
    }

    s_MatchOrder.push_back(matchPtr);
    return s_MatchTable[matchPtr];
}

// ----------------------------------------------------------------------------
// Helper: Freeze AI Tactical Sliders to Base Pre-Match Values
// ----------------------------------------------------------------------------

static void EnforceFrozenSliders(uintptr_t teamPtr, uintptr_t matchPtr) {
    if (!g_Config.FreezeAITactics) return;
    if (!IsValidPtr(teamPtr) || !IsValidPtr(matchPtr)) return;
    if (((*(uint8_t*)(teamPtr + 0x970)) & 3) != 0) return; // skip human/assisted

    ScopedLock lock;
    BaseSliders& base = s_BaseSliders[MakeTeamKey((int)matchPtr, teamPtr)];
    if (!base.captured) {
        base.mentality   = *(int8_t*)(teamPtr + 0x986);
        base.directness  = *(int8_t*)(teamPtr + 0x987);
        base.width       = *(int8_t*)(teamPtr + 0x988);
        base.tempo       = *(int8_t*)(teamPtr + 0x989);
        base.creative    = *(int8_t*)(teamPtr + 0x98A);
        base.timeWasting = *(int8_t*)(teamPtr + 0x98B);
        base.pressing    = *(int8_t*)(teamPtr + 0x98C);
        base.captured    = true;
        return;
    }

    bool restored = false;
    if (*(int8_t*)(teamPtr + 0x986) != base.mentality)   { *(int8_t*)(teamPtr + 0x986) = base.mentality;   *(int8_t*)(teamPtr + 0xEB7) = base.mentality;   restored = true; }
    if (*(int8_t*)(teamPtr + 0x987) != base.directness)  { *(int8_t*)(teamPtr + 0x987) = base.directness;  *(int8_t*)(teamPtr + 0xEB9) = base.directness;  restored = true; }
    if (*(int8_t*)(teamPtr + 0x988) != base.width)       { *(int8_t*)(teamPtr + 0x988) = base.width;       *(int8_t*)(teamPtr + 0xEB4) = base.width;       restored = true; }
    if (*(int8_t*)(teamPtr + 0x989) != base.tempo)       { *(int8_t*)(teamPtr + 0x989) = base.tempo;       *(int8_t*)(teamPtr + 0xEB8) = base.tempo;       restored = true; }
    if (*(int8_t*)(teamPtr + 0x98A) != base.creative)    { *(int8_t*)(teamPtr + 0x98A) = base.creative;    *(int8_t*)(teamPtr + 0xEBA) = base.creative;    restored = true; }
    if (*(int8_t*)(teamPtr + 0x98B) != base.timeWasting) { *(int8_t*)(teamPtr + 0x98B) = base.timeWasting; *(int8_t*)(teamPtr + 0xEBB) = base.timeWasting; restored = true; }
    if (*(int8_t*)(teamPtr + 0x98C) != base.pressing)    { *(int8_t*)(teamPtr + 0x98C) = base.pressing;    *(int8_t*)(teamPtr + 0xEB6) = base.pressing;    restored = true; }

    if (restored) {
        GetMatchCountersLocked((int)matchPtr).rubberbandCapped++;
    }
}

// ----------------------------------------------------------------------------
// 1. SmartSubstitutions (0x00A83FB0 - __thiscall on MATCH_CLUB*)
// ----------------------------------------------------------------------------
using EvalSubs_t = void(__thiscall*)(void* matchClub, uint8_t flags);
static EvalSubs_t Original_EvalSubs = nullptr;

static void __fastcall Hooked_EvalSubs(void* matchClub, void* /*edx*/, uint8_t flags) {
    if (g_Config.SmartSubstitutions && IsValidPtr((uintptr_t)matchClub) && flags == 0) {
        uintptr_t clubPtr  = (uintptr_t)matchClub;
        uintptr_t matchPtr = *(uintptr_t*)(clubPtr + 0x7E8);
        uintptr_t teamPtr  = *(uintptr_t*)(clubPtr + 0x530);

        if (IsValidPtr(matchPtr) && IsValidPtr(teamPtr) &&
            ((*(uint8_t*)(teamPtr + 0x970)) & 3) == 0) {

            int8_t subsLeft = *(int8_t*)(teamPtr + 0xF8C);
            int deadBall    = *(int*)(matchPtr + 0x653A0);
            int matchPhase  = *(int*)(matchPtr + 0x653A4);
            int minute      = (*(int*)(matchPtr + 0x5F254)) / 240;

            if (subsLeft > 0 && deadBall == 0 && matchPhase == 0 && minute >= 46 && minute <= 88) {
                int8_t squadCount = *(int8_t*)(clubPtr + 0x701);
                int* squadPlayers = (int*)(clubPtr + 0x53C);

                bool hasTiredOutfielder = false;
                for (int i = 0; i < squadCount && i < 18; ++i) {
                    uintptr_t pAddr = (uintptr_t)squadPlayers[i];
                    if (!IsValidPtr(pAddr)) continue;

                    if (*(int8_t*)(pAddr + 0xAD4) != 1) continue;          // must be active on pitch
                    if (((*(uint8_t*)(pAddr + 0x982)) & 1) != 0) continue; // skip GK

                    int condition = (int)(*(int8_t*)(pAddr + 0x972));
                    if ((minute >= 55 && condition < 60) || (minute >= 46 && condition < 50)) {
                        hasTiredOutfielder = true;
                        break;
                    }
                }

                if (hasTiredOutfielder) {
                    int* lastSubClock = (int*)(teamPtr + 0xA08);
                    if (*lastSubClock > 1200) {
                        *lastSubClock -= 1200;
                        ScopedLock lock;
                        GetMatchCountersLocked((int)matchPtr).subCooldownNudges++;
                    }
                }
            }
        }
    }

    Original_EvalSubs(matchClub, flags);

    if (IsValidPtr((uintptr_t)matchClub)) {
        uintptr_t clubPtr  = (uintptr_t)matchClub;
        uintptr_t matchPtr = *(uintptr_t*)(clubPtr + 0x7E8);
        uintptr_t teamPtr  = *(uintptr_t*)(clubPtr + 0x530);
        EnforceFrozenSliders(teamPtr, matchPtr);
    }
}

// ----------------------------------------------------------------------------
// 2. Freeze AI Tactical Sliders (0x00A71F70 & 0x00A6B3C0 - __thiscall on MATCH_TEAM*)
// ----------------------------------------------------------------------------
// 2. Freeze AI Tactical Sliders (0x00A71F70 & 0x00A6B3C0 - __thiscall on MATCH_TEAM*)
// ----------------------------------------------------------------------------
using UpdateTactics_t = void(__thiscall*)(void* team);
static UpdateTactics_t Original_UpdateTactics = nullptr;

static void __fastcall Hooked_UpdateTactics(void* team, void* /*edx*/) {
    if (!IsValidPtr((uintptr_t)team)) return;
    uintptr_t t = (uintptr_t)team;
    uintptr_t matchPtr = *(uintptr_t*)(t + 0x64);

    // Capture initial pre-match sliders BEFORE Original_UpdateTactics modifies them
    EnforceFrozenSliders(t, matchPtr);

    Original_UpdateTactics(team);

    // Immediately revert any slider drift written by Original_UpdateTactics
    EnforceFrozenSliders(t, matchPtr);
}

using TacticalShift_t = void(__thiscall*)(void* team, int param);
static TacticalShift_t Original_TacticalShift = nullptr;

static void __fastcall Hooked_TacticalShift(void* team, void* /*edx*/, int param) {
    if (!IsValidPtr((uintptr_t)team)) return;
    uintptr_t t = (uintptr_t)team;
    uintptr_t matchPtr = *(uintptr_t*)(t + 0x64);

    EnforceFrozenSliders(t, matchPtr);

    Original_TacticalShift(team, param);

    // Prevent formation/role shifts from changing AI team tactical sliders
    EnforceFrozenSliders(t, matchPtr);
}

// ----------------------------------------------------------------------------
// 3. Open-Play Pass, Cross, Long-Shot Discipline & Through-Ball Vision (0x00AB60D0)
//    Verified pitch coordinates: X in [0..760], Y in [0..1139] (~10.85 units/m)
//    Verified MATCH_PLAYER attributes (+0xF48..+0xFA4): internal 0..100 scale
//    Verified open-play actionIds: 0x64 = pass, 0x68 = through ball, 0x69 = cross
// ----------------------------------------------------------------------------
using EvalPassOptions_t = bool(__thiscall*)(void* player, int* outBestPass, uint8_t flags);
static EvalPassOptions_t Original_EvalPassOptions = nullptr;

static inline int GetAerialScore(uintptr_t p) {
    int heading  = *(int*)(p + 0xF54); // 0..100
    int jumping  = *(int*)(p + 0xF94); // 0..100
    int strength = *(int*)(p + 0xFA4); // 0..100
    int offBall  = *(int*)(p + 0xF78); // 0..100
    return heading * 2 + jumping * 2 + strength + offBall;
}

static bool __fastcall Hooked_EvalPassOptions(void* player, void* /*edx*/, int* outBestPass, uint8_t flags) {
    bool foundPass = Original_EvalPassOptions(player, outBestPass, flags);

    if (!foundPass || !IsValidPtr((uintptr_t)player) || !IsValidPtr((uintptr_t)outBestPass)) {
        return foundPass;
    }

    if (flags != 0) return foundPass;
    uintptr_t p = (uintptr_t)player;

    if (((*(uint8_t*)(p + 0x982)) & 1) != 0) return foundPass; // skip GK
    if (*(int8_t*)(p + 0xADD) != 0) return foundPass;          // skip set-piece taker lock

    uintptr_t matchPtr = *(uintptr_t*)(p + 0x64);
    if (!IsValidPtr(matchPtr) ||
        *(int*)(matchPtr + 0x653A0) != 0 ||
        *(int*)(matchPtr + 0x653A4) != 0) {
        return foundPass;
    }

    int actionId        = outBestPass[0x00];
    int passScore       = outBestPass[0x0C];
    uintptr_t targetPtr = static_cast<uintptr_t>(outBestPass[0x0E]);
    if (passScore <= 0 || !IsValidPtr(targetPtr)) return foundPass;

    int px = *(int*)(p + 0x44);
    int py = *(int*)(p + 0x48);
    int goalCenterX = *(int*)(p + 0x80);
    int goalY = (*(int8_t*)(p + 0x57) == 0)
        ? 0
        : *(int*)(p + 0x78);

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

    // A. SquarePassPriority (cutback from byline/wide box to central teammate)
    if (g_Config.SquarePassPriority && distToGoalLine < 180 && lateralOffset > 125) {
        if (targetDistToGoalLine < 200 &&
            targetLateralOffset < 140 &&
            targetLateralOffset + 50 < lateralOffset) {
            int teamwork  = *(int*)(p + 0xF7C); // 0..100
            int decisions = *(int*)(p + 0xF64); // 0..100
            int bonus = 240 + (teamwork + decisions) * 2;
            passScore += bonus;
            outBestPass[0x0C] = passScore;
            addSquare++;
        }
    }

    // B. LongShotDiscipline (200..380 units = 18m..35m zone; +0xF48 uses 0..100 scale, ~58 = 12/20)
    if (g_Config.LongShotDiscipline && distToGoalLine >= 200 && distToGoalLine <= 380) {
        int longShotsAttr   = *(int*)(p + 0xF48);  // 0..100
        int longShotsSlider = *(int*)(p + 0x1014); // 1..20
        if (longShotsAttr < 58 && longShotsSlider < 15 &&
            (targetDistToGoalLine + 15 < distToGoalLine || targetDistToGoalLine < 195) &&
            targetLateralOffset < 190) {
            int decisions = *(int*)(p + 0xF64); // 0..100
            int bonus = 120 + decisions * 2;
            passScore += bonus;
            outBestPass[0x0C] = passScore;
            addLongShot++;
        }
    }

    // C. ThroughBallVision (actionId 0x68 = open-play through ball)
    if (g_Config.ThroughBallVision && actionId == 0x68) {
        int creativity = *(int*)(p + 0xF60); // 0..100
        int passing    = *(int*)(p + 0xF58); // 0..100
        int decisions  = *(int*)(p + 0xF64); // 0..100
        int visionSum  = creativity + passing + decisions;
        if (visionSum >= 195 && targetDistToGoalLine + 35 < distToGoalLine) {
            int bonus = 100 + (visionSum - 195) * 3; // +100..+325 max
            passScore += bonus;
            outBestPass[0x0C] = passScore;
            addThruBall++;
        }
    }

    // D. BetterCrossTargeting (actionId 0x69 = open-play cross; MATCH_PLAYER +0x70 = MATCH_CLUB*)
    if (g_Config.BetterCrossTargeting && actionId == 0x69) {
        uintptr_t clubPtr = *(uintptr_t*)(p + 0x70);
        if (IsValidPtr(clubPtr)) {
            int currentAerial = GetAerialScore(targetPtr);
            int8_t squadCount = *(int8_t*)(clubPtr + 0x701);
            int* squadPlayers = (int*)(clubPtr + 0x53C);

            for (int i = 0; i < squadCount && i < 18; ++i) {
                uintptr_t tmAddr = static_cast<uintptr_t>(squadPlayers[i]);
                if (!IsValidPtr(tmAddr) || tmAddr == p || tmAddr == targetPtr) continue;
                if (*(int8_t*)(tmAddr + 0xAD4) != 1) continue;          // must be active on pitch
                if (((*(uint8_t*)(tmAddr + 0x982)) & 1) != 0) continue; // skip GK
                if (*(int8_t*)(tmAddr + 0xADD) != 0) continue;          // skip set-piece taker lock

                int tx = *(int*)(tmAddr + 0x44);
                int ty = *(int*)(tmAddr + 0x48);

                // Aerial scores are on 0..600 scale; require +80 (~13+ avg attribute edge)
                if (std::abs(ty - goalY) < 180 && std::abs(tx - goalCenterX) < 155) {
                    int tmAerial = GetAerialScore(tmAddr);
                    if (tmAerial > currentAerial + 80) {
                        outBestPass[0x01] = tx;
                        outBestPass[0x02] = ty;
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
    if (g_Config.RegenStaffAttributes && IsValidPtr((uintptr_t)res)) {
        uintptr_t np = (uintptr_t)res;
        ScopedLock lock;
        for (int offset = 0x1C; offset <= 0x23; ++offset) {
            *(uint8_t*)(np + offset) = (uint8_t)(6 + (NextRand() % 8));
        }
        s_RegenStaffSeeded++;
    }
    return res;
}

// ----------------------------------------------------------------------------
// Hook Registration
// ----------------------------------------------------------------------------
void InstallHooks() {
    if (!s_LockInit) {
        InitializeCriticalSection(&s_Lock);
        s_LockInit = true;
    }

    MH_CreateHook(
        (LPVOID)ADDR_UPDATE_TACTICS,
        (LPVOID)&Hooked_UpdateTactics,
        (LPVOID*)&Original_UpdateTactics
    );
    MH_CreateHook(
        (LPVOID)ADDR_TACTICAL_SHIFT,
        (LPVOID)&Hooked_TacticalShift,
        (LPVOID*)&Original_TacticalShift
    );
    MH_CreateHook(
        (LPVOID)ADDR_EVAL_SUBS,
        (LPVOID)&Hooked_EvalSubs,
        (LPVOID*)&Original_EvalSubs
    );
    MH_CreateHook(
        (LPVOID)ADDR_EVAL_PASS_OPTIONS,
        (LPVOID)&Hooked_EvalPassOptions,
        (LPVOID*)&Original_EvalPassOptions
    );
    MH_CreateHook(
        (LPVOID)ADDR_CONSTRUCT_NON_PLAYER,
        (LPVOID)&Hooked_ConstructNonPlayer,
        (LPVOID*)&Original_ConstructNonPlayer
    );
}

void RemoveHooks() {
    MH_RemoveHook((LPVOID)ADDR_UPDATE_TACTICS);
    MH_RemoveHook((LPVOID)ADDR_TACTICAL_SHIFT);
    MH_RemoveHook((LPVOID)ADDR_EVAL_SUBS);
    MH_RemoveHook((LPVOID)ADDR_EVAL_PASS_OPTIONS);
    MH_RemoveHook((LPVOID)ADDR_CONSTRUCT_NON_PLAYER);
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
        LeaveCriticalSection(&s_Lock);
        DeleteCriticalSection(&s_Lock);
        s_LockInit = false;
        }
    }
} // namespace MatchAI
