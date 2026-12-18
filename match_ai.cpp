#include "match_ai.h"
#include "config.h"
#include "MinHook.h"
#include <windows.h>
#include <cstdint>
#include <cstdlib>

namespace MatchAI {

// 100% Ghidra-verified function entry points in fm.exe (Image Base 0x00400000):
constexpr uintptr_t ADDR_UPDATE_TACTICS    = 0x00A71F70; // FUN_00a71f70
constexpr uintptr_t ADDR_EVAL_SUBS         = 0x00A83FB0; // FUN_00a83fb0
constexpr uintptr_t ADDR_EVAL_PASS_OPTIONS = 0x00AB60D0; // FUN_00ab60d0

// ----------------------------------------------------------------------------
// 1. SmartSubstitutions (0x00A83FB0)
//    Prevents AI managers from waiting until the 75th+ minute when an active
//    outfield player's condition drops heavily in the second half.
// ----------------------------------------------------------------------------
using EvalSubs_t = void(__thiscall*)(void* aiManager, uint8_t flags);
static EvalSubs_t Original_EvalSubs = nullptr;

static void __fastcall Hooked_EvalSubs(void* aiManager, void* /*edx*/, uint8_t flags) {
    if (g_Config.SmartSubstitutions && aiManager && flags == 0) {
        uintptr_t t = reinterpret_cast<uintptr_t>(aiManager);

        // Skip human-controlled teams ((*(byte*)(aiManager + 0x970) & 1) != 0)
        if ((*reinterpret_cast<uint8_t*>(t + 0x970) & 1) == 0) {
            int8_t subsLeft = *reinterpret_cast<int8_t*>(t + 0xF8C);
            int matchPtr    = *reinterpret_cast<int*>(t + 0x64);
            int clubPtr     = *reinterpret_cast<int*>(t + 0x68);

            if (subsLeft > 0 && matchPtr && clubPtr) {
                int minute = *reinterpret_cast<int*>(static_cast<uintptr_t>(matchPtr) + 0x5F254) / 240;
                int8_t squadCount = *reinterpret_cast<int8_t*>(static_cast<uintptr_t>(clubPtr) + 0x701);
                int* squadPlayers = reinterpret_cast<int*>(static_cast<uintptr_t>(clubPtr) + 0x53C);

                bool hasTiredOutfielder = false;
                for (int i = 0; i < squadCount && i < 18; ++i) {
                    int p = squadPlayers[i];
                    if (!p) continue;
                    uintptr_t pAddr = static_cast<uintptr_t>(p);

                    // Active on pitch (status == 1) and outfield player ((flags & 1) == 0)
                    if (*reinterpret_cast<int8_t*>(pAddr + 0xAD4) != 1) continue;
                    if ((*reinterpret_cast<uint8_t*>(pAddr + 0x982) & 1) != 0) continue;

                    int condition = static_cast<int>(*reinterpret_cast<int8_t*>(pAddr + 0x972));
                    if ((minute >= 55 && condition < 60) || (minute >= 46 && condition < 50)) {
                        hasTiredOutfielder = true;
                        break;
                    }
                }

                // Relax the cooldown timer (aiManager + 0xA08) so the AI evaluates a sub sooner
                if (hasTiredOutfielder) {
                    int* lastSubClock = reinterpret_cast<int*>(t + 0xA08);
                    if (*lastSubClock > 1200) {
                        *lastSubClock -= 1200;
                    }
                }
            }
        }
    }

    Original_EvalSubs(aiManager, flags);
}

// ----------------------------------------------------------------------------
// 2. AdaptiveAIMentality (0x00A71F70)
//    Applies a relative, personality-preserving nudge to Mentality (0x986/0xEB7),
//    Tempo (0x989/0xEB8), and Closing Down (0x98C/0xEB6) late in close matches.
// ----------------------------------------------------------------------------
using UpdateTactics_t = void(__fastcall*)(void* team);
static UpdateTactics_t Original_UpdateTactics = nullptr;

static inline int8_t ClampSlider(int val, int lo, int hi) {
    if (val < lo) return static_cast<int8_t>(lo);
    if (val > hi) return static_cast<int8_t>(hi);
    return static_cast<int8_t>(val);
}

static void __fastcall Hooked_UpdateTactics(void* team) {
    Original_UpdateTactics(team);

    if (!g_Config.AdaptiveAIMentality || !team) return;

    uintptr_t t = reinterpret_cast<uintptr_t>(team);

    // Skip human-controlled teams ((*(byte*)(team + 0x970) & 3) != 0)
    if ((*reinterpret_cast<uint8_t*>(t + 0x970) & 3) != 0) return;

    int matchPtr = *reinterpret_cast<int*>(t + 0x64);
    if (!matchPtr) return;

    int minute = *reinterpret_cast<int*>(static_cast<uintptr_t>(matchPtr) + 0x5F254) / 240;
    if (minute < 72) return;

    int goalDiff = *reinterpret_cast<int*>(t + 0x9E8);

    int myClub  = *reinterpret_cast<int*>(t + 0x68);
    int oppClub = *reinterpret_cast<int*>(t + 0x6C);
    int repDiff = 0;
    if (myClub && oppClub) {
        int16_t myRep  = *reinterpret_cast<int16_t*>(static_cast<uintptr_t>(myClub) + 0xEC);
        int16_t oppRep = *reinterpret_cast<int16_t*>(static_cast<uintptr_t>(oppClub) + 0xEC);
        repDiff = static_cast<int>(myRep) - static_cast<int>(oppRep);
    }

    int8_t* mentality   = reinterpret_cast<int8_t*>(t + 0x986);
    int8_t* mentalityBk = reinterpret_cast<int8_t*>(t + 0xEB7);
    int8_t* tempo       = reinterpret_cast<int8_t*>(t + 0x989);
    int8_t* tempoBk     = reinterpret_cast<int8_t*>(t + 0xEB8);
    int8_t* pressing    = reinterpret_cast<int8_t*>(t + 0x98C);
    int8_t* pressingBk  = reinterpret_cast<int8_t*>(t + 0xEB6);

    // Chasing a 1-goal deficit late: +2 relative nudge (unless massive underdog with repDiff < -2500)
    if (goalDiff == -1 && minute >= 72 && repDiff >= -2500) {
        int8_t newMent  = ClampSlider(static_cast<int>(*mentality) + 2, 1, 18);
        int8_t newTempo = ClampSlider(static_cast<int>(*tempo)     + 1, 1, 18);
        int8_t newPress = ClampSlider(static_cast<int>(*pressing)  + 2, 1, 18);

        if (newMent  > *mentality) { *mentality = newMent;   *mentalityBk = newMent; }
        if (newTempo > *tempo)     { *tempo     = newTempo;  *tempoBk     = newTempo; }
        if (newPress > *pressing)  { *pressing  = newPress;  *pressingBk  = newPress; }
    }
    // Protecting a 1-goal lead in the final 10 minutes: -2 relative nudge (never below 9)
    else if (goalDiff == 1 && minute >= 80) {
        int8_t newMent  = ClampSlider(static_cast<int>(*mentality) - 2, 9, 20);
        int8_t newTempo = ClampSlider(static_cast<int>(*tempo)     - 2, 8, 20);

        if (newMent  < *mentality) { *mentality = newMent;   *mentalityBk = newMent; }
        if (newTempo < *tempo)     { *tempo     = newTempo;  *tempoBk     = newTempo; }
    }
}

// ----------------------------------------------------------------------------
// 3. SquarePassPriority & BetterCrossTargeting (0x00AB60D0)
//    Runs inside MATCH_PLAYER::evaluate_pass_options during open play.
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

    if (!foundPass || !player || !outBestPass) {
        return foundPass;
    }

    // Open play only (skip set pieces, goalkeepers, and non-zero flag evaluations)
    if (flags != 0) return foundPass;
    uintptr_t p = reinterpret_cast<uintptr_t>(player);
    if ((*reinterpret_cast<uint8_t*>(p + 0x982) & 1) != 0) return foundPass;
    if (*reinterpret_cast<int8_t*>(p + 0xADD) != 0) return foundPass;

    int matchPtr = *reinterpret_cast<int*>(p + 0x64);
    if (!matchPtr || *reinterpret_cast<int*>(static_cast<uintptr_t>(matchPtr) + 0x653A0) != 0) {
        return foundPass;
    }

    int actionId     = outBestPass[0x00];
    int passScore    = outBestPass[0x0C];
    int targetPlayer = outBestPass[0x0E];
    if (passScore <= 0 || !targetPlayer) return foundPass;

    int px = *reinterpret_cast<int*>(p + 0x44);
    int py = *reinterpret_cast<int*>(p + 0x48);
    int goalCenterX = *reinterpret_cast<int*>(p + 0x80);
    int goalY = (*reinterpret_cast<int8_t*>(p + 0x57) == 0)
        ? 0
        : *reinterpret_cast<int*>(p + 0x78);

    int distToGoalLine = std::abs(py - goalY);
    int lateralOffset  = std::abs(px - goalCenterX);

    // A. SquarePassPriority: ball carrier is wide near the opponent's byline
    if (g_Config.SquarePassPriority && distToGoalLine < 165 && lateralOffset > 115) {
        int targetX = outBestPass[0x01];
        int targetY = outBestPass[0x02];

        int targetDistToGoalLine = std::abs(targetY - goalY);
        int targetLateralOffset  = std::abs(targetX - goalCenterX);

        if (targetDistToGoalLine < 185 &&
            targetLateralOffset < 135 &&
            targetLateralOffset + 45 < lateralOffset) {
            int teamwork  = *reinterpret_cast<int*>(p + 0xF7C);
            int decisions = *reinterpret_cast<int*>(p + 0xF64);
            int bonus = 420 + (teamwork + decisions) * 10;
            outBestPass[0x0C] = passScore + bonus;
            passScore = outBestPass[0x0C];
        }
    }

    // B. BetterCrossTargeting: actionId 0x2BD..0x2C0 is an open-play cross from wide
    if (g_Config.BetterCrossTargeting && actionId >= 0x2BD && actionId <= 0x2C0) {
        int matchTeamPtr = *reinterpret_cast<int*>(p + 0x70);
        if (matchTeamPtr) {
            int currentAerial = GetAerialScore(static_cast<uintptr_t>(targetPlayer));
            int* teamPlayers = reinterpret_cast<int*>(static_cast<uintptr_t>(matchTeamPtr) + 0x5DC);

            for (int i = 0; i < 11; ++i) {
                int tm = teamPlayers[i];
                if (!tm || static_cast<uintptr_t>(tm) == p || tm == targetPlayer) continue;
                    uintptr_t tmAddr = static_cast<uintptr_t>(tm);
                if ((reinterpret_cast<uint8_t>(tmAddr + 0x982) & 1) != 0) continue;
                    int tx = reinterpret_cast<int>(tmAddr + 0x44);
                    int ty = reinterpret_cast<int>(tmAddr + 0x48);
                if (std::abs(ty - goalY) < 155 && std::abs(tx - goalCenterX) < 145) {
                    int tmAerial = GetAerialScore(tmAddr);
                if (tmAerial > currentAerial + 16) {
                        outBestPass[0x01] = tx;
                        outBestPass[0x02] = ty;
                        outBestPass[0x0E] = tm;
                        outBestPass[0x0C] = passScore + 120;
                        targetPlayer = tm;
                        currentAerial = tmAerial;
                    }
                }
            }
        }
    }
    return foundPass;
    }
    // ----------------------------------------------------------------------------
    // Hook Registration
    // ----------------------------------------------------------------------------
    void InstallHooks() {
    MH_CreateHook(
        reinterpret_cast(ADDR_UPDATE_TACTICS),
        reinterpret_cast(&Hooked_UpdateTactics),
        reinterpret_cast<LPVOID*>(&Original_UpdateTactics)
        );
    MH_CreateHook(
        reinterpret_cast(ADDR_EVAL_SUBS),
        reinterpret_cast(&Hooked_EvalSubs),
        reinterpret_cast<LPVOID*>(&Original_EvalSubs)
        );
    MH_CreateHook(
        reinterpret_cast(ADDR_EVAL_PASS_OPTIONS),
        reinterpret_cast(&Hooked_EvalPassOptions),
        reinterpret_cast<LPVOID*>(&Original_EvalPassOptions)
        );
    }
    void RemoveHooks() {
        MH_RemoveHook(reinterpret_cast(ADDR_UPDATE_TACTICS));
        MH_RemoveHook(reinterpret_cast(ADDR_EVAL_SUBS));
        MH_RemoveHook(reinterpret_cast(ADDR_EVAL_PASS_OPTIONS));
    }
} // namespace MatchAI
