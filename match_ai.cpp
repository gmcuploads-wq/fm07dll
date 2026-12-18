#include "pch.h"
#include "hooks.h"
#include "config.h"
#include <cmath>
#include <algorithm>

// ============================================================================
// FM 2007 (v7.0.2) Match Engine & Tactical AI Improvements
// Verified offsets against fm.exe (Image Base 0x00400000):
//   0x00A6A9B0 : TEAM::evaluate_substitutions (SmartSubstitutions)
//   0x00A66C10 : TEAM::update_tactical_mentality (AdaptiveAIMentality)
//   0x00ACA6D0 : MATCH_PLAYER::choose_cross_target (BetterCrossTargeting)
//   0x00AB60D0 : MATCH_PLAYER::evaluate_pass_options (SquarePassPriority)
// ============================================================================

namespace MatchAI {

// ----------------------------------------------------------------------------
// 1. SmartSubstitutions (0x00A6A9B0)
// ----------------------------------------------------------------------------
typedef void(__thiscall* EvalSubs_t)(void* team, int matchPtr);
static EvalSubs_t oEvalSubs = nullptr;

static void __fastcall hkEvalSubs(void* team, void* /*edx*/, int matchPtr) {
    if (!g_Config.SmartSubstitutions || !team || !matchPtr) {
        oEvalSubs(team, matchPtr);
        return;
    }

    // Current match clock in seconds (match + 0x5F254, 4 ticks/sec -> / 240 = minute)
    int currentTick = *(int*)(matchPtr + 0x5F254);
    int minute = currentTick / 240;

    // Scan active on-pitch players (team + 0x5DC array, count at team + 0x638)
    uint8_t playerCount = *(uint8_t*)((uintptr_t)team + 0x638);
    int* players = (int*)((uintptr_t)team + 0x5DC);

    for (uint8_t i = 0; i < playerCount && i < 11; ++i) {
        int p = players[i];
        if (!p) continue;

        // Skip goalkeeper (flag at p + 0x982 bit 0)
        if ((*(uint8_t*)(p + 0x982) & 1) != 0) continue;

        // Condition / stamina scale (p + 0x972, 0..100)
        int condition = (int)(*(int8_t*)(p + 0x972));

        // Lower fatigue threshold slightly so AI reacts before players hit red condition
        if ((minute >= 55 && condition < 62) || (minute >= 45 && condition < 52)) {
            // Nudge player fatigue accumulator (p + 0xC0) so vanilla sub evaluator prioritizes them
            int* fatigueAcc = (int*)(p + 0xC0);
            if (*fatigueAcc < 8500) {
                *fatigueAcc = 8500;
            }
        }
    }

    oEvalSubs(team, matchPtr);
}

// ----------------------------------------------------------------------------
// 2. AdaptiveAIMentality (0x00A66C10)
// ----------------------------------------------------------------------------
typedef void(__thiscall* UpdateMentality_t)(void* team);
static UpdateMentality_t oUpdateMentality = nullptr;

static void __fastcall hkUpdateMentality(void* team, void* /*edx*/) {
    oUpdateMentality(team);

    if (!g_Config.AdaptiveAIMentality || !team) return;

    int matchPtr = *(int*)((uintptr_t)team + 0x7E8);
    if (!matchPtr) return;

    // Skip human-controlled teams (isHuman flag at team + 0x530 -> + 0x970 bit 0)
    int managerPtr = *(int*)((uintptr_t)team + 0x530);
    if (managerPtr && ((*(uint8_t*)(managerPtr + 0x970) & 1) != 0)) return;

    int minute = *(int*)(matchPtr + 0x5F254) / 240;
    if (minute < 65) return;

    // Goals scored by this team vs opponent (team + 0x720 / opponent at match + 0x5F22C / 0x5F230)
    int teamA = *(int*)(matchPtr + 0x5F22C);
    int teamB = *(int*)(matchPtr + 0x5F230);
    int oppTeam = ((uintptr_t)team == (uintptr_t)teamA) ? teamB : teamA;
    if (!oppTeam) return;

    int myGoals = *(int*)((uintptr_t)team + 0x720);
    int oppGoals = *(int*)((uintptr_t)oppTeam + 0x720);
    int goalDiff = myGoals - oppGoals;

    // Team mentality slider (team + 0x988, 1..20)
    int8_t* teamMentality = (int8_t*)((uintptr_t)team + 0x988);

    // Chasing a 1-goal deficit late: push mentality up to at least 15 (Attacking)
    if (goalDiff == -1 && minute >= 72 && *teamMentality < 15) {
        *teamMentality = 15;
    }
    // Protecting a 1-goal lead in the final 10 minutes: tighten up from reckless >16 to 12
    else if (goalDiff == 1 && minute >= 80 && *teamMentality > 15) {
        *teamMentality = 12;
    }
}

// ----------------------------------------------------------------------------
// 3. BetterCrossTargeting (0x00ACA6D0)
// ----------------------------------------------------------------------------
typedef int(__thiscall* ChooseCrossTarget_t)(void* player, int outTargetX, int outTargetY, int flags);
static ChooseCrossTarget_t oChooseCrossTarget = nullptr;

static int __fastcall hkChooseCrossTarget(void* player, void* /*edx*/, int outTargetX, int outTargetY, int flags) {
    int bestTarget = oChooseCrossTarget(player, outTargetX, outTargetY, flags);

    if (!g_Config.BetterCrossTargeting || !player || !bestTarget) {
        return bestTarget;
    }

    // Check if there is a significantly stronger aerial target unmarked in the box
    int teamPtr = *(int*)((uintptr_t)player + 0x68);
    if (!teamPtr) return bestTarget;

    auto getAerialScore = [](int p) -> int {
        // Heading (0xF54), Jumping (0xF94), Strength (0xFA4), Off the Ball (0xF78)
        int heading  = *(int*)(p + 0xF54);
        int jumping  = *(int*)(p + 0xF94);
        int strength = *(int*)(p + 0xFA4);
        int offBall  = *(int*)(p + 0xF78);
        return heading * 2 + jumping * 2 + strength + offBall;
    };

    int currentScore = getAerialScore(bestTarget);
    int goalY = (*(int8_t*)((uintptr_t)player + 0x57) == 0) ? 0 : *(int*)((uintptr_t)player + 0x78);
    int goalCenterX = *(int*)((uintptr_t)player + 0x80);

    uint8_t count = *(uint8_t*)((uintptr_t)teamPtr + 0x638);
    int* teammates = (int*)((uintptr_t)teamPtr + 0x5DC);

    for (uint8_t i = 0; i < count && i < 11; ++i) {
        int tm = teammates[i];
        if (!tm || tm == (int)(uintptr_t)player || tm == bestTarget) continue;
        if ((*(uint8_t*)(tm + 0x982) & 1) != 0) continue; // skip GK

        int tx = *(int*)(tm + 0x44);
        int ty = *(int*)(tm + 0x48);
        if (std::abs(ty - goalY) < 150 && std::abs(tx - goalCenterX) < 140) {
            int tmScore = getAerialScore(tm);
            if (tmScore > currentScore + 18) {
                bestTarget = tm;
                currentScore = tmScore;
                if (outTargetX) *(int*)outTargetX = tx;
                if (outTargetY) *(int*)outTargetY = ty;
            }
        }
    }

    return bestTarget;
}

// ----------------------------------------------------------------------------
// 4. SquarePassPriority (0x00AB60D0)
//    Fixes players blasting shots from tight byline angles instead of squaring
//    the ball across the box for an open teammate tap-in.
// ----------------------------------------------------------------------------
typedef bool(__thiscall* EvalPassOptions_t)(void* player, int* outBestPass, uint8_t flags);
static EvalPassOptions_t oEvalPassOptions = nullptr;

static bool __fastcall hkEvalPassOptions(void* player, void* /*edx*/, int* outBestPass, uint8_t flags) {
    bool foundPass = oEvalPassOptions(player, outBestPass, flags);

    if (!g_Config.SquarePassPriority || !foundPass || !player || !outBestPass) {
        return foundPass;
    }

    // Only apply during open play (flags == 0, not a set piece, not goalkeeper)
    if (flags != 0) return foundPass;
    if ((*(uint8_t*)((uintptr_t)player + 0x982) & 1) != 0) return foundPass;
    if (*(int8_t*)((uintptr_t)player + 0xADD) != 0) return foundPass;

    int matchPtr = *(int*)((uintptr_t)player + 0x64);
    if (!matchPtr || *(int*)(matchPtr + 0x653A0) != 0) return foundPass;

    // outBestPass[0x0C] (+0x30) = pass utility score, outBestPass[0x0E] (+0x38) = target teammate
    int passScore = outBestPass[0x0C];
    int targetPlayer = outBestPass[0x0E];
    if (passScore <= 0 || !targetPlayer) return foundPass;

    int px = *(int*)((uintptr_t)player + 0x44);
    int py = *(int*)((uintptr_t)player + 0x48);
    int goalCenterX = *(int*)((uintptr_t)player + 0x80);
    int goalY = (*(int8_t*)((uintptr_t)player + 0x57) == 0) ? 0 : *(int*)((uintptr_t)player + 0x78);

    int distToGoalLine = std::abs(py - goalY);
    int lateralOffset  = std::abs(px - goalCenterX);

    // Ball carrier is wide near the opponent's byline (acute shooting angle)
    if (distToGoalLine < 165 && lateralOffset > 115) {
        int targetX = outBestPass[0x01];
        int targetY = outBestPass[0x02];

        int targetDistToGoalLine = std::abs(targetY - goalY);
        int targetLateralOffset  = std::abs(targetX - goalCenterX);

        // Target teammate is in a central scoring area inside the penalty box
        if (targetDistToGoalLine < 185 &&
            targetLateralOffset < 135 &&
            targetLateralOffset + 45 < lateralOffset) {
            // Scale bonus by passer's Teamwork (0xF7C) & Decisions (0xF64)
            int teamwork  = *(int*)((uintptr_t)player + 0xF7C);
            int decisions = *(int*)((uintptr_t)player + 0xF64);
            int bonus = 420 + (teamwork + decisions) * 10;
            outBestPass[0x0C] = passScore + bonus;
        }
    }

    return foundPass;
}

// ----------------------------------------------------------------------------
// Initialization
// ----------------------------------------------------------------------------
void Install() {
    Hooks::CreateAndEnable(0x00A6A9B0, &hkEvalSubs,         reinterpret_cast<void**>(&oEvalSubs));
    Hooks::CreateAndEnable(0x00A66C10, &hkUpdateMentality,  reinterpret_cast<void**>(&oUpdateMentality));
    Hooks::CreateAndEnable(0x00ACA6D0, &hkChooseCrossTarget, reinterpret_cast<void**>(&oChooseCrossTarget));
    Hooks::CreateAndEnable(0x00AB60D0, &hkEvalPassOptions,  reinterpret_cast<void**>(&oEvalPassOptions));
}

} // namespace MatchAI
