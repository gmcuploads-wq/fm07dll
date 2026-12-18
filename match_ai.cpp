#include "match_ai.h"
#include "config.h"
#include "MinHook.h"
#include <windows.h>
#include <cstdint>
#include <cmath>
#include <cstdlib>

namespace MatchAI {

constexpr uintptr_t ADDR_EVAL_SUBS          = 0x00A6A9B0;
constexpr uintptr_t ADDR_UPDATE_MENTALITY   = 0x00A66C10;
constexpr uintptr_t ADDR_CHOOSE_CROSS       = 0x00ACA6D0;
constexpr uintptr_t ADDR_EVAL_PASS_OPTIONS  = 0x00AB60D0;

// ----------------------------------------------------------------------------
// 1. SmartSubstitutions (0x00A6A9B0)
// ----------------------------------------------------------------------------
using EvalSubs_t = void(__thiscall*)(void* team, int matchPtr);
static EvalSubs_t Original_EvalSubs = nullptr;

static void __fastcall Hooked_EvalSubs(void* team, void* /*edx*/, int matchPtr) {
    if (!g_Config.SmartSubstitutions || !team || !matchPtr) {
        Original_EvalSubs(team, matchPtr);
        return;
    }

    int currentTick = *reinterpret_cast<int*>(matchPtr + 0x5F254);
    int minute = currentTick / 240;

    uint8_t playerCount = *reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(team) + 0x638);
    int* players = reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(team) + 0x5DC);

    for (uint8_t i = 0; i < playerCount && i < 11; ++i) {
        int p = players[i];
        if (!p) continue;
        if ((*reinterpret_cast<uint8_t*>(p + 0x982) & 1) != 0) continue; // skip GK

        int condition = static_cast<int>(*reinterpret_cast<int8_t*>(p + 0x972));
        if ((minute >= 55 && condition < 62) || (minute >= 45 && condition < 52)) {
            int* fatigueAcc = reinterpret_cast<int*>(p + 0xC0);
            if (*fatigueAcc < 8500) {
                *fatigueAcc = 8500;
            }
        }
    }

    Original_EvalSubs(team, matchPtr);
}

// ----------------------------------------------------------------------------
// 2. AdaptiveAIMentality (0x00A66C10)
// ----------------------------------------------------------------------------
using UpdateMentality_t = void(__thiscall*)(void* team);
static UpdateMentality_t Original_UpdateMentality = nullptr;

static void __fastcall Hooked_UpdateMentality(void* team, void* /*edx*/) {
    Original_UpdateMentality(team);

    if (!g_Config.AdaptiveAIMentality || !team) return;

    int matchPtr = *reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(team) + 0x7E8);
    if (!matchPtr) return;

    // Skip human-controlled teams
    int managerPtr = *reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(team) + 0x530);
    if (managerPtr && ((*reinterpret_cast<uint8_t*>(managerPtr + 0x970) & 1) != 0)) return;

    int minute = *reinterpret_cast<int*>(matchPtr + 0x5F254) / 240;
    if (minute < 65) return;

    int teamA = *reinterpret_cast<int*>(matchPtr + 0x5F22C);
    int teamB = *reinterpret_cast<int*>(matchPtr + 0x5F230);
    int oppTeam = (reinterpret_cast<uintptr_t>(team) == static_cast<uintptr_t>(teamA)) ? teamB : teamA;
    if (!oppTeam) return;

    int myGoals  = *reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(team) + 0x720);
    int oppGoals = *reinterpret_cast<int*>(static_cast<uintptr_t>(oppTeam) + 0x720);
    int goalDiff = myGoals - oppGoals;

    int8_t* teamMentality = reinterpret_cast<int8_t*>(reinterpret_cast<uintptr_t>(team) + 0x988);

    if (goalDiff == -1 && minute >= 72 && *teamMentality < 15) {
        *teamMentality = 15;
    } else if (goalDiff == 1 && minute >= 80 && *teamMentality > 15) {
        *teamMentality = 12;
    }
}

// ----------------------------------------------------------------------------
// 3. BetterCrossTargeting (0x00ACA6D0)
// ----------------------------------------------------------------------------
using ChooseCrossTarget_t = int(__thiscall*)(void* player, int outTargetX, int outTargetY, int flags);
static ChooseCrossTarget_t Original_ChooseCrossTarget = nullptr;

static int __fastcall Hooked_ChooseCrossTarget(void* player, void* /*edx*/, int outTargetX, int outTargetY, int flags) {
    int bestTarget = Original_ChooseCrossTarget(player, outTargetX, outTargetY, flags);

    if (!g_Config.BetterCrossTargeting || !player || !bestTarget) {
        return bestTarget;
    }

    int teamPtr = *reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(player) + 0x68);
    if (!teamPtr) return bestTarget;

    auto getAerialScore = [](int p) -> int {
        int heading  = *reinterpret_cast<int*>(p + 0xF54);
        int jumping  = *reinterpret_cast<int*>(p + 0xF94);
        int strength = *reinterpret_cast<int*>(p + 0xFA4);
        int offBall  = *reinterpret_cast<int*>(p + 0xF78);
        return heading * 2 + jumping * 2 + strength + offBall;
    };

    int currentScore = getAerialScore(bestTarget);
    int goalY = (*reinterpret_cast<int8_t*>(reinterpret_cast<uintptr_t>(player) + 0x57) == 0)
        ? 0
        : *reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(player) + 0x78);
    int goalCenterX = *reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(player) + 0x80);

    uint8_t count = *reinterpret_cast<uint8_t*>(static_cast<uintptr_t>(teamPtr) + 0x638);
    int* teammates = reinterpret_cast<int*>(static_cast<uintptr_t>(teamPtr) + 0x5DC);

    for (uint8_t i = 0; i < count && i < 11; ++i) {
        int tm = teammates[i];
        if (!tm || tm == static_cast<int>(reinterpret_cast<uintptr_t>(player)) || tm == bestTarget) continue;
        if ((*reinterpret_cast<uint8_t*>(tm + 0x982) & 1) != 0) continue;

        int tx = *reinterpret_cast<int*>(tm + 0x44);
        int ty = *reinterpret_cast<int*>(tm + 0x48);
        if (std::abs(ty - goalY) < 150 && std::abs(tx - goalCenterX) < 140) {
            int tmScore = getAerialScore(tm);
            if (tmScore > currentScore + 18) {
                bestTarget = tm;
                currentScore = tmScore;
                if (outTargetX) *reinterpret_cast<int*>(outTargetX) = tx;
                if (outTargetY) *reinterpret_cast<int*>(outTargetY) = ty;
            }
        }
    }

    return bestTarget;
}

// ----------------------------------------------------------------------------
// 4. SquarePassPriority (0x00AB60D0)
// ----------------------------------------------------------------------------
using EvalPassOptions_t = bool(__thiscall*)(void* player, int* outBestPass, uint8_t flags);
static EvalPassOptions_t Original_EvalPassOptions = nullptr;

static bool __fastcall Hooked_EvalPassOptions(void* player, void* /*edx*/, int* outBestPass, uint8_t flags) {
    bool foundPass = Original_EvalPassOptions(player, outBestPass, flags);

    if (!g_Config.SquarePassPriority || !foundPass || !player || !outBestPass) {
        return foundPass;
    }

    if (flags != 0) return foundPass;
    if ((*reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(player) + 0x982) & 1) != 0) return foundPass;
    if (*reinterpret_cast<int8_t*>(reinterpret_cast<uintptr_t>(player) + 0xADD) != 0) return foundPass;

    int matchPtr = *reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(player) + 0x64);
    if (!matchPtr || *reinterpret_cast<int*>(matchPtr + 0x653A0) != 0) return foundPass;

    int passScore    = outBestPass[0x0C];
    int targetPlayer = outBestPass[0x0E];
    if (passScore <= 0 || !targetPlayer) return foundPass;

    int px = *reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(player) + 0x44);
    int py = *reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(player) + 0x48);
    int goalCenterX = *reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(player) + 0x80);
    int goalY = (*reinterpret_cast<int8_t*>(reinterpret_cast<uintptr_t>(player) + 0x57) == 0)
        ? 0
        : *reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(player) + 0x78);

    int distToGoalLine = std::abs(py - goalY);
    int lateralOffset  = std::abs(px - goalCenterX);

    if (distToGoalLine < 165 && lateralOffset > 115) {
        int targetX = outBestPass[0x01];
        int targetY = outBestPass[0x02];

        int targetDistToGoalLine = std::abs(targetY - goalY);
        int targetLateralOffset  = std::abs(targetX - goalCenterX);

        if (targetDistToGoalLine < 185 &&
            targetLateralOffset < 135 &&
            targetLateralOffset + 45 < lateralOffset) {
            int teamwork  = *reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(player) + 0xF7C);
            int decisions = *reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(player) + 0xF64);
            int bonus = 420 + (teamwork + decisions) * 10;
            outBestPass[0x0C] = passScore + bonus;
        }
    }

    return foundPass;
}

// ----------------------------------------------------------------------------
// Hook Registration
// ----------------------------------------------------------------------------
void InstallHooks() {
    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_EVAL_SUBS),
        reinterpret_cast<LPVOID>(&Hooked_EvalSubs),
        reinterpret_cast<LPVOID*>(&Original_EvalSubs)
    );
    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_UPDATE_MENTALITY),
        reinterpret_cast<LPVOID>(&Hooked_UpdateMentality),
        reinterpret_cast<LPVOID*>(&Original_UpdateMentality)
    );
    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_CHOOSE_CROSS),
        reinterpret_cast<LPVOID>(&Hooked_ChooseCrossTarget),
        reinterpret_cast<LPVOID*>(&Original_ChooseCrossTarget)
    );
    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_EVAL_PASS_OPTIONS),
        reinterpret_cast<LPVOID>(&Hooked_EvalPassOptions),
        reinterpret_cast<LPVOID*>(&Original_EvalPassOptions)
    );
}

void RemoveHooks() {
    MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_EVAL_SUBS));
    MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_UPDATE_MENTALITY));
    MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_CHOOSE_CROSS));
    MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_EVAL_PASS_OPTIONS));
}

} // namespace MatchAI

