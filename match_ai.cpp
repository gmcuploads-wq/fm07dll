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
constexpr uintptr_t ADDR_UPDATE_TACTICS       = 0x00A71F70; // __fastcall, 0 stack args
constexpr uintptr_t ADDR_EVAL_SUBS            = 0x00A83FB0; // __thiscall, 1 stack arg (RET 4)
constexpr uintptr_t ADDR_EVAL_PASS_OPTIONS    = 0x00AB60D0; // __thiscall, 2 stack args (RET 8)
constexpr uintptr_t ADDR_CONSTRUCT_NON_PLAYER = 0x00823990; // __fastcall, 0 stack args

// ----------------------------------------------------------------------------
// Per-Match Telemetry (deduplicated: 1 clean summary line per completed match)
// ----------------------------------------------------------------------------
struct MatchCounters {
    uint32_t subCooldownNudges = 0;
    uint32_t rubberbandCapped  = 0;
    uint32_t mentalityChasing  = 0;
    uint32_t mentalityHolding  = 0;
    uint32_t squarePassBoosts  = 0;
    uint32_t crossRedirects    = 0;
    uint32_t longShotPasses    = 0;
    uint32_t throughBallBoosts = 0;

    bool HasActivity() const {
        return (subCooldownNudges + rubberbandCapped + mentalityChasing +
                mentalityHolding + squarePassBoosts + crossRedirects +
                longShotPasses + throughBallBoosts) > 0;
    }
};

static std::unordered_map<int, MatchCounters> s_MatchTable;
static std::deque<int> s_MatchOrder;
static uint32_t s_RegenStaffSeeded = 0;
static uint32_t s_RngState = 0x5F3759DF;

static inline uint32_t NextRand() {
    s_RngState ^= s_RngState << 13;
    s_RngState ^= s_RngState >> 17;
    s_RngState ^= s_RngState << 5;
    return s_RngState;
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
            "[Match 0x%08X] Subs=%u | AntiRB=%u | Ment(Chase=%u,Hold=%u) | Square=%u | Cross=%u | LongShot=%u | ThruBall=%u | Staff=%u\n",
            static_cast<uint32_t>(matchPtr),
            c.subCooldownNudges,
            c.rubberbandCapped,
            c.mentalityChasing,
            c.mentalityHolding,
            c.squarePassBoosts,
            c.crossRedirects,
            c.longShotPasses,
            c.throughBallBoosts,
            s_RegenStaffSeeded
        );
        fclose(f);
    }
}

static MatchCounters& GetMatchCounters(int matchPtr) {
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
    }

    s_MatchOrder.push_back(matchPtr);
    return s_MatchTable[matchPtr];
}

// ----------------------------------------------------------------------------
// 1. SmartSubstitutions (0x00A83FB0)
// ----------------------------------------------------------------------------
using EvalSubs_t = void(__thiscall*)(void* aiManager, uint8_t flags);
static EvalSubs_t Original_EvalSubs = nullptr;

static void __fastcall Hooked_EvalSubs(void* aiManager, void* /*edx*/, uint8_t flags) {
    if (g_Config.SmartSubstitutions && aiManager && flags == 0) {
        uintptr_t t = (uintptr_t)aiManager;

        if (((*(uint8_t*)(t + 0x970)) & 1) == 0) {
            int8_t subsLeft = *(int8_t*)(t + 0xF8C);
            int matchPtr    = *(int*)(t + 0x64);
            int clubPtr     = *(int*)(t + 0x68);

            if (subsLeft > 0 && matchPtr && clubPtr) {
                int minute = (*(int*)((uintptr_t)matchPtr + 0x5F254)) / 240;
                int8_t squadCount = *(int8_t*)((uintptr_t)clubPtr + 0x701);
                int* squadPlayers = (int*)((uintptr_t)clubPtr + 0x53C);

                bool hasTiredOutfielder = false;
                for (int i = 0; i < squadCount && i < 18; ++i) {
                    int p = squadPlayers[i];
                    if (!p) continue;
                    uintptr_t pAddr = (uintptr_t)p;

                    if (*(int8_t*)(pAddr + 0xAD4) != 1) continue;          // must be active on pitch
                    if (((*(uint8_t*)(pAddr + 0x982)) & 1) != 0) continue; // skip GK

                    int condition = (int)(*(int8_t*)(pAddr + 0x972));
                    if ((minute >= 55 && condition < 60) || (minute >= 46 && condition < 50)) {
                        hasTiredOutfielder = true;
                        break;
                    }
                }

                if (hasTiredOutfielder) {
                    int* lastSubClock = (int*)(t + 0xA08);
                    if (*lastSubClock > 1200) {
                        *lastSubClock -= 1200;
                        GetMatchCounters(matchPtr).subCooldownNudges++;
                    }
                }
            }
        }
    }

    Original_EvalSubs(aiManager, flags);
}

// ----------------------------------------------------------------------------
// 2. AdaptiveAIMentality & Anti-Rubberband Dampener (0x00A71F70)
//    Vanilla FUN_00a71f70 escalates AI Pressing quadratically ((2-GD)^2) and
//    Direct Passing cubically (-GD^3) when trailing. We snapshot pre-call
//    sliders and cap single-tick spikes so AI adjustments stay realistic.
// ----------------------------------------------------------------------------
using UpdateTactics_t = void(__fastcall*)(void* team);
static UpdateTactics_t Original_UpdateTactics = nullptr;

static inline int8_t ClampSlider(int val, int lo, int hi) {
    if (val < lo) return (int8_t)lo;
    if (val > hi) return (int8_t)hi;
    return (int8_t)val;
}

static void __fastcall Hooked_UpdateTactics(void* team) {
    if (!team) return;

    uintptr_t t = (uintptr_t)team;

    // Human-controlled / assisted teams: let vanilla copy UI sliders untouched
    if (((*(uint8_t*)(t + 0x970)) & 3) != 0) {
        Original_UpdateTactics(team);
        return;
    }

    // Snapshot AI sliders BEFORE vanilla runs its quadratic/cubic comeback formulas
    int8_t prevMent   = *(int8_t*)(t + 0x986);
    int8_t prevDirect = *(int8_t*)(t + 0x987);
    int8_t prevTempo  = *(int8_t*)(t + 0x989);
    int8_t prevPress  = *(int8_t*)(t + 0x98C);

    Original_UpdateTactics(team);

    int matchPtr = *(int*)(t + 0x64);
    if (!matchPtr) return;

    int minute   = (*(int*)((uintptr_t)matchPtr + 0x5F254)) / 240;
    int goalDiff = *(int32_t*)(t + 0x9E8); // Verified int32_t at +0x9E8

    int8_t* mentality   = (int8_t*)(t + 0x986);
    int8_t* mentalityBk = (int8_t*)(t + 0xEB7);
    int8_t* directness  = (int8_t*)(t + 0x987);
    int8_t* directBk    = (int8_t*)(t + 0xEB9);
    int8_t* tempo       = (int8_t*)(t + 0x989);
    int8_t* tempoBk     = (int8_t*)(t + 0xEB8);
    int8_t* pressing    = (int8_t*)(t + 0x98C);
    int8_t* pressingBk  = (int8_t*)(t + 0xEB6);

    // Flatten vanilla's quadratic Pressing & cubic Direct Passing rubberbanding when behind
    if (goalDiff < 0 && prevMent > 0 && prevPress > 0) {
        bool capped = false;
        int maxAllowed = (minute >= 75) ? 18 : 16;

        if (*pressing > prevPress + 1) {
            *pressing   = ClampSlider((int)prevPress + 1, 1, maxAllowed);
            *pressingBk = *pressing;
            capped = true;
        }
        if (*directness > prevDirect + 1) {
            *directness = ClampSlider((int)prevDirect + 1, 1, maxAllowed);
            *directBk   = *directness;
            capped = true;
        }
        if (*mentality > prevMent + 1) {
            *mentality   = ClampSlider((int)prevMent + 1, 1, maxAllowed);
            *mentalityBk = *mentality;
            capped = true;
        }
        if (*tempo > prevTempo + 1) {
            *tempo   = ClampSlider((int)prevTempo + 1, 1, maxAllowed);
            *tempoBk = *tempo;
            capped = true;
        }

        if (capped) {
            GetMatchCounters(matchPtr).rubberbandCapped++;
        }
    }

    if (!g_Config.AdaptiveAIMentality || minute < 70) return;

    int myClub  = *(int*)(t + 0x68);
    int oppClub = *(int*)(t + 0x6C);
    int repDiff = 0;
    if (myClub && oppClub) {
        int16_t myRep  = *(int16_t*)((uintptr_t)myClub + 0xEC);
        int16_t oppRep = *(int16_t*)((uintptr_t)oppClub + 0xEC);
        repDiff = (int)myRep - (int)oppRep;
    }

    // Controlled late-game push when down by 1 (without stacking onto a vanilla surge)
    if (goalDiff == -1 && minute >= 70 && repDiff >= -3500) {
        int8_t targetMent  = ClampSlider((int)prevMent  + 2, 1, 18);
        int8_t targetPress = ClampSlider((int)prevPress + 2, 1, 18);

        bool changed = false;
        if (targetMent  > *mentality) { *mentality = targetMent;   *mentalityBk = targetMent;  changed = true; }
        if (targetPress > *pressing)  { *pressing  = targetPress;  *pressingBk  = targetPress; changed = true; }
        if (changed) GetMatchCounters(matchPtr).mentalityChasing++;
    }
    // Controlled game-management wind-down when leading by 1 late
    else if (goalDiff == 1 && minute >= 80) {
        int8_t targetMent  = ClampSlider((int)(*mentality) - 2, 9, 20);
        int8_t targetTempo = ClampSlider((int)(*tempo)     - 2, 8, 20);

        bool changed = false;
        if (targetMent  < *mentality) { *mentality = targetMent;   *mentalityBk = targetMent;  changed = true; }
        if (targetTempo < *tempo)     { *tempo     = targetTempo;  *tempoBk     = targetTempo; changed = true; }
        if (changed) GetMatchCounters(matchPtr).mentalityHolding++;
    }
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

    if (!foundPass || !player || !outBestPass) {
        return foundPass;
    }

    if (flags != 0) return foundPass;
    uintptr_t p = (uintptr_t)player;

    if (((*(uint8_t*)(p + 0x982)) & 1) != 0) return foundPass; // skip GK
    if (*(int8_t*)(p + 0xADD) != 0) return foundPass;          // skip set-piece taker lock

    int matchPtr = *(int*)(p + 0x64);
    if (!matchPtr || *(int*)((uintptr_t)matchPtr + 0x653A0) != 0) {
        return foundPass;
    }

    int actionId     = outBestPass[0x00];
    int passScore    = outBestPass[0x0C];
    int targetPlayer = outBestPass[0x0E];
    if (passScore <= 0 || !targetPlayer) return foundPass;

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

    MatchCounters& stats = GetMatchCounters(matchPtr);

    // A. SquarePassPriority (cutback from byline/wide box to central teammate)
    //    Attributes at +0xF7C/+0xF64 are 0..100 (~50..90), so * 2 yields +200..+360
    if (g_Config.SquarePassPriority && distToGoalLine < 180 && lateralOffset > 125) {
        if (targetDistToGoalLine < 200 &&
            targetLateralOffset < 140 &&
            targetLateralOffset + 50 < lateralOffset) {
            int teamwork  = *(int*)(p + 0xF7C); // 0..100
            int decisions = *(int*)(p + 0xF64); // 0..100
            int bonus = 240 + (teamwork + decisions) * 2;
            passScore += bonus;
            outBestPass[0x0C] = passScore;
            stats.squarePassBoosts++;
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
            stats.longShotPasses++;
        }
    }

    // C. ThroughBallVision (actionId 0x68 = open-play through ball)
    //    Attributes are 0..100 each (sum 0..300; 195 = avg 13/20, 270 = avg 18/20)
    if (g_Config.ThroughBallVision && actionId == 0x68) {
        int creativity = *(int*)(p + 0xF60); // 0..100
        int passing    = *(int*)(p + 0xF58); // 0..100
        int decisions  = *(int*)(p + 0xF64); // 0..100
        int visionSum  = creativity + passing + decisions;
        if (visionSum >= 195 && targetDistToGoalLine + 35 < distToGoalLine) {
            int bonus = 100 + (visionSum - 195) * 3; // +100..+325 max
            passScore += bonus;
            outBestPass[0x0C] = passScore;
            stats.throughBallBoosts++;
        }
    }

    // D. BetterCrossTargeting (actionId 0x69 = open-play cross)
    if (g_Config.BetterCrossTargeting && actionId == 0x69) {
        int clubPtr = *(int*)(p + 0x68);
        if (clubPtr) {
            int currentAerial = GetAerialScore((uintptr_t)targetPlayer);
            int8_t squadCount = *(int8_t*)((uintptr_t)clubPtr + 0x701);
            int* squadPlayers = (int*)((uintptr_t)clubPtr + 0x53C);

            for (int i = 0; i < squadCount && i < 18; ++i) {
                int tm = squadPlayers[i];
                if (!tm || (uintptr_t)tm == p || tm == targetPlayer) continue;
                uintptr_t tmAddr = (uintptr_t)tm;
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
                        outBestPass[0x0E] = tm;
                        passScore += 140;
                        outBestPass[0x0C] = passScore;
                        targetPlayer = tm;
                        currentAerial = tmAerial;
                        stats.crossRedirects++;
                    }
                }
            }
        }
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
    if (g_Config.RegenStaffAttributes && res) {
        uintptr_t np = (uintptr_t)res;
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
    MH_CreateHook(
        (LPVOID)ADDR_UPDATE_TACTICS,
        (LPVOID)&Hooked_UpdateTactics,
        (LPVOID*)&Original_UpdateTactics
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
    for (int matchPtr : s_MatchOrder) {
        auto it = s_MatchTable.find(matchPtr);
        if (it != s_MatchTable.end()) {
            WriteMatchLine(matchPtr, it->second);
        }
    }
    s_MatchTable.clear();
    s_MatchOrder.clear();

    MH_RemoveHook((LPVOID)ADDR_UPDATE_TACTICS);
    MH_RemoveHook((LPVOID)ADDR_EVAL_SUBS);
    MH_RemoveHook((LPVOID)ADDR_EVAL_PASS_OPTIONS);
    MH_RemoveHook((LPVOID)ADDR_CONSTRUCT_NON_PLAYER);
}

} // namespace MatchAI
