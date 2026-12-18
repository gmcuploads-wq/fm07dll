#include "match_ai.h"
#include "config.h"
#include "MinHook.h"
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace MatchAI {

// 100% Ghidra-verified function entry points in fm.exe (Image Base 0x00400000):
constexpr uintptr_t ADDR_UPDATE_TACTICS       = 0x00A71F70; // FUN_00a71f70
constexpr uintptr_t ADDR_EVAL_SUBS            = 0x00A83FB0; // FUN_00a83fb0
constexpr uintptr_t ADDR_EVAL_PASS_OPTIONS    = 0x00AB60D0; // FUN_00ab60d0
constexpr uintptr_t ADDR_CONSTRUCT_NON_PLAYER = 0x00823990; // FUN_00823990
constexpr uintptr_t ADDR_ROLL_POSITIONS       = 0x00BEA790; // FUN_00bea790
constexpr uintptr_t ADDR_ROLL_POTENTIAL       = 0x00B73DE0; // FUN_00b73de0
constexpr uintptr_t ADDR_GET_YOUTH_RATING     = 0x00B582C0; // FUN_00b582c0

using GetClubYouthRating_t = int(__fastcall*)(int club);
static const GetClubYouthRating_t GetClubYouthRating = (GetClubYouthRating_t)ADDR_GET_YOUTH_RATING;

// ----------------------------------------------------------------------------
// Lightweight Per-Match Telemetry (flushed once per match when DebugLogging=1)
// ----------------------------------------------------------------------------
struct MatchTelemetry {
    int      activeMatchPtr     = 0;
    uint32_t subCooldownNudges  = 0;
    uint32_t mentalityChasing   = 0;
    uint32_t mentalityHolding   = 0;
    uint32_t squarePassBoosts   = 0;
    uint32_t crossRedirects     = 0;
    uint32_t longShotPasses     = 0;
    uint32_t throughBallBoosts  = 0;
    uint32_t fullbacksCreated   = 0;
    uint32_t youthPABoosts      = 0;
    uint32_t regenStaffSeeded   = 0;

    bool HasMatchActivity() const {
        return (subCooldownNudges + mentalityChasing + mentalityHolding +
                squarePassBoosts + crossRedirects + longShotPasses +
                throughBallBoosts) > 0;
    }

    void ResetMatchCounters(int newMatchPtr) {
        activeMatchPtr    = newMatchPtr;
        subCooldownNudges = 0;
        mentalityChasing  = 0;
        mentalityHolding  = 0;
        squarePassBoosts  = 0;
        crossRedirects    = 0;
        longShotPasses    = 0;
        throughBallBoosts = 0;
    }
};

static MatchTelemetry s_Stats;
static uint32_t s_RngState = 0x5F3759DF;

static inline uint32_t NextRand() {
    s_RngState ^= s_RngState << 13;
    s_RngState ^= s_RngState >> 17;
    s_RngState ^= s_RngState << 5;
    return s_RngState;
}

static std::string GetTelemetryLogPath() {
    char exePath[MAX_PATH] = { 0 };
    GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    std::string dir(exePath);
    size_t pos = dir.find_last_of("\\/");
    if (pos != std::string::npos) {
        dir = dir.substr(0, pos + 1);
    }
    return dir + "fm07_match_ai.log";
}

static void TrackMatchTransition(int matchPtr) {
    if (!g_Config.DebugLogging || !matchPtr || matchPtr == s_Stats.activeMatchPtr) {
        return;
    }

    if (s_Stats.activeMatchPtr != 0 && s_Stats.HasMatchActivity()) {
        FILE* f = nullptr;
        if (fopen_s(&f, GetTelemetryLogPath().c_str(), "a") == 0 && f) {
            fprintf(f,
                "[Match 0x%08X] Subs=%u | Ment(+2=%u,-2=%u) | Square=%u | Cross=%u | LongShot=%u | ThruBall=%u | Fullbacks=%u | YouthPA=%u | Staff=%u\n",
                (uint32_t)s_Stats.activeMatchPtr,
                s_Stats.subCooldownNudges,
                s_Stats.mentalityChasing,
                s_Stats.mentalityHolding,
                s_Stats.squarePassBoosts,
                s_Stats.crossRedirects,
                s_Stats.longShotPasses,
                s_Stats.throughBallBoosts,
                s_Stats.fullbacksCreated,
                s_Stats.youthPABoosts,
                s_Stats.regenStaffSeeded
            );
            fclose(f);
        }
    }

    s_Stats.ResetMatchCounters(matchPtr);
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
                TrackMatchTransition(matchPtr);

                int minute = (*(int*)((uintptr_t)matchPtr + 0x5F254)) / 240;
                int8_t squadCount = *(int8_t*)((uintptr_t)clubPtr + 0x701);
                int* squadPlayers = (int*)((uintptr_t)clubPtr + 0x53C);

                bool hasTiredOutfielder = false;
                for (int i = 0; i < squadCount && i < 18; ++i) {
                    int p = squadPlayers[i];
                    if (!p) continue;
                    uintptr_t pAddr = (uintptr_t)p;

                    if (*(int8_t*)(pAddr + 0xAD4) != 1) continue;
                    if (((*(uint8_t*)(pAddr + 0x982)) & 1) != 0) continue;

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
                        s_Stats.subCooldownNudges++;
                    }
                }
            }
        }
    }

    Original_EvalSubs(aiManager, flags);
}

// ----------------------------------------------------------------------------
// 2. AdaptiveAIMentality (0x00A71F70)
// ----------------------------------------------------------------------------
using UpdateTactics_t = void(__fastcall*)(void* team);
static UpdateTactics_t Original_UpdateTactics = nullptr;

static inline int8_t ClampSlider(int val, int lo, int hi) {
    if (val < lo) return (int8_t)lo;
    if (val > hi) return (int8_t)hi;
    return (int8_t)val;
}

static void __fastcall Hooked_UpdateTactics(void* team) {
    Original_UpdateTactics(team);

    if (!g_Config.AdaptiveAIMentality || !team) return;

    uintptr_t t = (uintptr_t)team;

    if (((*(uint8_t*)(t + 0x970)) & 3) != 0) return;

    int matchPtr = *(int*)(t + 0x64);
    if (!matchPtr) return;

    TrackMatchTransition(matchPtr);

    int minute = (*(int*)((uintptr_t)matchPtr + 0x5F254)) / 240;
    if (minute < 72) return;

    int goalDiff = *(int*)(t + 0x9E8);

    int myClub  = *(int*)(t + 0x68);
    int oppClub = *(int*)(t + 0x6C);
    int repDiff = 0;
    if (myClub && oppClub) {
        int16_t myRep  = *(int16_t*)((uintptr_t)myClub + 0xEC);
        int16_t oppRep = *(int16_t*)((uintptr_t)oppClub + 0xEC);
        repDiff = (int)myRep - (int)oppRep;
    }

    int8_t* mentality   = (int8_t*)(t + 0x986);
    int8_t* mentalityBk = (int8_t*)(t + 0xEB7);
    int8_t* tempo       = (int8_t*)(t + 0x989);
    int8_t* tempoBk     = (int8_t*)(t + 0xEB8);
    int8_t* pressing    = (int8_t*)(t + 0x98C);
    int8_t* pressingBk  = (int8_t*)(t + 0xEB6);

    if (goalDiff == -1 && minute >= 72 && repDiff >= -2500) {
        int8_t newMent  = ClampSlider((int)(*mentality) + 2, 1, 18);
        int8_t newTempo = ClampSlider((int)(*tempo)     + 1, 1, 18);
        int8_t newPress = ClampSlider((int)(*pressing)  + 2, 1, 18);

        bool changed = false;
        if (newMent  > *mentality) { *mentality = newMent;   *mentalityBk = newMent;  changed = true; }
        if (newTempo > *tempo)     { *tempo     = newTempo;  *tempoBk     = newTempo; changed = true; }
        if (newPress > *pressing)  { *pressing  = newPress;  *pressingBk  = newPress; changed = true; }
        if (changed) s_Stats.mentalityChasing++;
    }
    else if (goalDiff == 1 && minute >= 80) {
        int8_t newMent  = ClampSlider((int)(*mentality) - 2, 9, 20);
        int8_t newTempo = ClampSlider((int)(*tempo)     - 2, 8, 20);

        bool changed = false;
        if (newMent  < *mentality) { *mentality = newMent;   *mentalityBk = newMent;  changed = true; }
        if (newTempo < *tempo)     { *tempo     = newTempo;  *tempoBk     = newTempo; changed = true; }
        if (changed) s_Stats.mentalityHolding++;
    }
}

// ----------------------------------------------------------------------------
// 3. Open-Play Pass, Cross, Long-Shot Discipline & Through-Ball Vision (0x00AB60D0)
// ----------------------------------------------------------------------------
using EvalPassOptions_t = bool(__thiscall*)(void* player, int* outBestPass, uint8_t flags);
static EvalPassOptions_t Original_EvalPassOptions = nullptr;

static inline int GetAerialScore(uintptr_t p) {
    int heading  = *(int*)(p + 0xF54);
    int jumping  = *(int*)(p + 0xF94);
    int strength = *(int*)(p + 0xFA4);
    int offBall  = *(int*)(p + 0xF78);
    return heading * 2 + jumping * 2 + strength + offBall;
}

static bool __fastcall Hooked_EvalPassOptions(void* player, void* /*edx*/, int* outBestPass, uint8_t flags) {
    bool foundPass = Original_EvalPassOptions(player, outBestPass, flags);

    if (!foundPass || !player || !outBestPass) {
        return foundPass;
    }

    if (flags != 0) return foundPass;
    uintptr_t p = (uintptr_t)player;
    if (((*(uint8_t*)(p + 0x982)) & 1) != 0) return foundPass;
    if (*(int8_t*)(p + 0xADD) != 0) return foundPass;

    int matchPtr = *(int*)(p + 0x64);
    if (!matchPtr || *(int*)((uintptr_t)matchPtr + 0x653A0) != 0) {
        return foundPass;
    }

        TrackMatchTransition(matchPtr);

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

    // A. SquarePassPriority
    if (g_Config.SquarePassPriority && distToGoalLine < 165 && lateralOffset > 115) {
        if (targetDistToGoalLine < 185 &&
            targetLateralOffset < 135 &&
            targetLateralOffset + 45 < lateralOffset) {
            int teamwork  = *(int*)(p + 0xF7C);
            int decisions = *(int*)(p + 0xF64);
            int bonus = 420 + (teamwork + decisions) * 10;
            passScore += bonus;
            outBestPass[0x0C] = passScore;
            s_Stats.squarePassBoosts++;
        }
    }

    // B. LongShotDiscipline
    if (g_Config.LongShotDiscipline && distToGoalLine > 185 && distToGoalLine < 360) {
        int longShotsAttr   = *(int*)(p + 0xF48);
        int longShotsSlider = *(int*)(p + 0x1014);
        if (longShotsAttr < 11 && longShotsSlider < 15 &&
            targetDistToGoalLine + 30 < distToGoalLine &&
            targetLateralOffset < 175) {
            int decisions = *(int*)(p + 0xF64);
            int bonus = 140 + decisions * 8;
            passScore += bonus;
            outBestPass[0x0C] = passScore;
            s_Stats.longShotPasses++;
        }
    }

    // C. ThroughBallVision
    if (g_Config.ThroughBallVision && actionId == 0x72) {
        int creativity = *(int*)(p + 0xF60);
        int passing    = *(int*)(p + 0xF58);
        int decisions  = *(int*)(p + 0xF64);
        int visionSum  = creativity + passing + decisions;
        if (visionSum >= 42) {
            int bonus = 90 + (visionSum - 42) * 10;
            passScore += bonus;
            outBestPass[0x0C] = passScore;
            s_Stats.throughBallBoosts++;
        }
    }

    // D. BetterCrossTargeting
    if (g_Config.BetterCrossTargeting && actionId >= 0x2BD && actionId <= 0x2C0) {
        int matchTeamPtr = *(int*)(p + 0x70);
        if (matchTeamPtr) {
            int currentAerial = GetAerialScore((uintptr_t)targetPlayer);
            int* teamPlayers = (int*)((uintptr_t)matchTeamPtr + 0x5DC);

            for (int i = 0; i < 11; ++i) {
                int tm = teamPlayers[i];
                if (!tm || (uintptr_t)tm == p || tm == targetPlayer) continue;
                uintptr_t tmAddr = (uintptr_t)tm;
                if (((*(uint8_t*)(tmAddr + 0x982)) & 1) != 0) continue;

                int tx = *(int*)(tmAddr + 0x44);
                int ty = *(int*)(tmAddr + 0x48);

                if (std::abs(ty - goalY) < 155 && std::abs(tx - goalCenterX) < 145) {
                    int tmAerial = GetAerialScore(tmAddr);
                    if (tmAerial > currentAerial + 16) {
                        outBestPass[0x01] = tx;
                        outBestPass[0x02] = ty;
                        outBestPass[0x0E] = tm;
                        passScore += 120;
                        outBestPass[0x0C] = passScore;
                        targetPlayer = tm;
                        currentAerial = tmAerial;
                        s_Stats.crossRedirects++;
                    }
                }
            }
        }
    }

    return foundPass;
}

// ----------------------------------------------------------------------------
// 4. NewgenPositionBalance (0x00BEA790)
// ----------------------------------------------------------------------------
using RollPositions_t = uint32_t(__thiscall*)(void* actualPlayer, void* person, char flags);
static RollPositions_t Original_RollPositions = nullptr;

static uint32_t __fastcall Hooked_RollPositions(void* actualPlayer, void* /*edx*/, void* person, char flags) {
    uint32_t res = Original_RollPositions(actualPlayer, person, flags);

    if (g_Config.NewgenPositionBalance && actualPlayer && res != 0) {
        uintptr_t ap = (uintptr_t)actualPlayer;
        uint8_t gk  = *(uint8_t*)(ap + 0x1C);
        uint8_t dl  = *(uint8_t*)(ap + 0x1E);
        uint8_t dc  = *(uint8_t*)(ap + 0x1F);
        uint8_t dr  = *(uint8_t*)(ap + 0x20);
        uint8_t ml  = *(uint8_t*)(ap + 0x22);
        uint8_t mc  = *(uint8_t*)(ap + 0x23);
        uint8_t mr  = *(uint8_t*)(ap + 0x24);
        uint8_t aml = *(uint8_t*)(ap + 0x25);
        uint8_t amr = *(uint8_t*)(ap + 0x27);
        uint8_t wbl = *(uint8_t*)(ap + 0x29);
        uint8_t wbr = *(uint8_t*)(ap + 0x2A);

        bool isCentralOnly = (gk < 15) && (dc == 20 || mc == 20) &&
                             (dl < 15 && dr < 15 && wbl < 15 && wbr < 15 &&
                              ml < 15 && mr < 15 && aml < 15 && amr < 15);

        if (isCentralOnly && (NextRand() % 100) < 28) {
            bool leftSide = (NextRand() & 1) == 0;
            uint8_t secondaryWB  = (uint8_t)(15 + (NextRand() % 4));
            uint8_t secondaryMid = (uint8_t)(12 + (NextRand() % 4));
            uint8_t demotedCent  = (uint8_t)(10 + (NextRand() % 4));

            if (dc == 20) *(uint8_t*)(ap + 0x1F) = demotedCent;
            if (mc == 20) *(uint8_t*)(ap + 0x23) = demotedCent;

            if (leftSide) {
                *(uint8_t*)(ap + 0x1E) = 20;
                *(uint8_t*)(ap + 0x29) = secondaryWB;
                if (ml < secondaryMid) *(uint8_t*)(ap + 0x22) = secondaryMid;
            } else {
                *(uint8_t*)(ap + 0x20) = 20;
                *(uint8_t*)(ap + 0x2A) = secondaryWB;
                if (mr < secondaryMid) *(uint8_t*)(ap + 0x24) = secondaryMid;
            }
            s_Stats.fullbacksCreated++;
        }
    }

    return res;
}

// ----------------------------------------------------------------------------
// 5. YouthAcademyScaling (0x00B73DE0 + 0x00B582C0)
// ----------------------------------------------------------------------------
using RollPotential_t = uint32_t(__thiscall*)(void* actualPlayer, int clubPtr, char role);
static RollPotential_t Original_RollPotential = nullptr;

static uint32_t __fastcall Hooked_RollPotential(void* actualPlayer, void* /*edx*/, int clubPtr, char role) {
    uint32_t res = Original_RollPotential(actualPlayer, clubPtr, role);

    if (g_Config.YouthAcademyScaling && actualPlayer && clubPtr != 0) {
        uintptr_t ap = (uintptr_t)actualPlayer;
        int16_t pa = *(int16_t*)(ap + 0x16);

        if (pa >= 95 && pa < 180) {
            int youthRating = GetClubYouthRating(clubPtr);
            if (youthRating >= 75) {
                int bonus = 6 + ((youthRating - 75) * 8) / 25;
                int newPA = (int)pa + bonus;
                if (newPA > 185) newPA = 185;
                if (newPA > pa) {
                    *(int16_t*)(ap + 0x16) = (int16_t)newPA;
                    s_Stats.youthPABoosts++;
                }
            }
        }
    }

    return res;
}

// ----------------------------------------------------------------------------
// 6. RegenStaffAttributes (0x00823990)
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
        s_Stats.regenStaffSeeded++;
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
        (LPVOID)ADDR_ROLL_POSITIONS,
        (LPVOID)&Hooked_RollPositions,
        (LPVOID*)&Original_RollPositions
    );
    MH_CreateHook(
        (LPVOID)ADDR_ROLL_POTENTIAL,
        (LPVOID)&Hooked_RollPotential,
        (LPVOID*)&Original_RollPotential
    );
    MH_CreateHook(
        (LPVOID)ADDR_CONSTRUCT_NON_PLAYER,
        (LPVOID)&Hooked_ConstructNonPlayer,
        (LPVOID*)&Original_ConstructNonPlayer
    );
}

void RemoveHooks() {
    MH_RemoveHook((LPVOID)ADDR_UPDATE_TACTICS);
    MH_RemoveHook((LPVOID)ADDR_EVAL_SUBS);
    MH_RemoveHook((LPVOID)ADDR_EVAL_PASS_OPTIONS);
    MH_RemoveHook((LPVOID)ADDR_ROLL_POSITIONS);
    MH_RemoveHook((LPVOID)ADDR_ROLL_POTENTIAL);
    MH_RemoveHook((LPVOID)ADDR_CONSTRUCT_NON_PLAYER);
}

} // namespace MatchAI


