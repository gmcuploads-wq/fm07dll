#include "match_ai.h"
#include "config.h"
#include "MinHook.h"
#include <windows.h>

namespace {

    // -------------------------------------------------------------------------
    // FM 2007 (base 0x00400000) Function Addresses
    // -------------------------------------------------------------------------
    constexpr uintptr_t ADDR_LOAD_FORMATION_PRESET = 0x0084E370; // bool __thiscall (void* this, char formationId, uint16_t version)
    constexpr uintptr_t ADDR_EVAL_SUITABILITY       = 0x00A4BEC0; // int  __thiscall (void* player, ...)
    constexpr uintptr_t ADDR_APPLY_EVENT_RATING     = 0x00A4FAA0; // void __thiscall (void* player, int delta)
    constexpr uintptr_t ADDR_LOAD_TACTICS           = 0x00A75E00; // void __fastcall (void* aiMgr)
    constexpr uintptr_t ADDR_EVAL_TACTICS_SUBS      = 0x00A83FB0; // void __fastcall (void* aiMgr, uint8_t evalFlags)

    // -------------------------------------------------------------------------
    // Verified Struct Offsets
    // -------------------------------------------------------------------------
    // MATCH
    constexpr size_t OFF_MATCH_TICK         = 0x5F254; // int: 8 ticks/sec, 480 ticks/min

    // TEAM
    constexpr size_t OFF_TEAM_PLAYERS       = 0x053C;  // MATCH_PLAYER* array
    constexpr size_t OFF_TEAM_SQUAD_COUNT   = 0x0701;  // char

    // MATCH_MANAGER
    constexpr size_t OFF_AIMGR_MATCH        = 0x0064;  // MATCH*
    constexpr size_t OFF_AIMGR_TEAM         = 0x0068;  // TEAM*
    constexpr size_t OFF_AIMGR_IS_HUMAN     = 0x0967;  // char (0 = AI, 1 = Human)
    constexpr size_t OFF_AIMGR_PREF_FORM    = 0x0969;  // char (Preferred formation ID)
    constexpr size_t OFF_AIMGR_ATT_FORM     = 0x096A;  // char (Attacking formation ID)
    constexpr size_t OFF_AIMGR_LAST_EVAL    = 0x0A08;  // int (Last tactical/sub eval tick)
    constexpr size_t OFF_AIMGR_ACTIVE_FORM  = 0x0F74;  // char (Active formation ID)
    constexpr size_t OFF_AIMGR_SUBS_LEFT    = 0x0F8C;  // char (Remaining subs)

    // MATCH_PLAYER
    constexpr size_t OFF_PLAYER_BASE_COND   = 0x00BC;  // int (0..10000)
    constexpr size_t OFF_PLAYER_FATIGUE     = 0x00C0;  // int (accumulated drain)
    constexpr size_t OFF_PLAYER_SLOT        = 0x0915;  // char (0..10)
    constexpr size_t OFF_PLAYER_ROLE_FLAGS  = 0x0982;  // uint8_t (bit 0 = GK)
    constexpr size_t OFF_PLAYER_STATUS      = 0x0AD4;  // char (1 = On pitch)
    constexpr size_t OFF_PLAYER_RATING      = 0x0CC4;  // int (1000..10000 -> 1.0..10.0)

    // Thread-local tracker for the MATCH_MANAGER currently inside load_tactics()
    thread_local uintptr_t g_currentLoadTacticsMgr = 0;

    // -------------------------------------------------------------------------
    // Original Function Typedefs & Trampolines
    // -------------------------------------------------------------------------
    using EvalTacticsSubs_t = void(__fastcall*)(uintptr_t aiMgr, uint8_t evalFlags);
    using LoadTactics_t     = void(__fastcall*)(uintptr_t aiMgr);
    using LoadFormation_t   = char(__fastcall*)(uintptr_t thisPtr, uintptr_t edx, char formationId, uint16_t version);
    using ApplyRating_t     = void(__fastcall*)(uintptr_t player, uintptr_t edx, int delta);
    using EvalSuitability_t = int(__fastcall*)(
        uintptr_t player, uintptr_t edx,
        uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4,
        uint32_t a5, uint32_t a6, uint32_t a7, uint32_t a8, uint32_t a9);

    EvalTacticsSubs_t oEvalTacticsSubs = nullptr;
    LoadTactics_t     oLoadTactics     = nullptr;
    LoadFormation_t   oLoadFormation   = nullptr;
    ApplyRating_t     oApplyRating     = nullptr;
    EvalSuitability_t oEvalSuitability = nullptr;

    // -------------------------------------------------------------------------
    // Helpers
    // -------------------------------------------------------------------------
    inline int GetLiveCondition(uintptr_t player) {
        int baseCond = *reinterpret_cast<int*>(player + OFF_PLAYER_BASE_COND);
        int fatigue  = *reinterpret_cast<int*>(player + OFF_PLAYER_FATIGUE);
        int cond = (baseCond - fatigue) / 100;
        if (cond < 0) return 0;
        if (cond > 10000) return 10000;
        return cond;
    }

    // -------------------------------------------------------------------------
    // Hook 1: MATCH_MANAGER::eval_tactics_subs (0x00A83FB0)
    // Accelerates AI substitution checks after minute 55 when starters are
    // visibly fatigued (< 66% condition) or playing poorly (< 5.8 rating).
    // -------------------------------------------------------------------------
    void __fastcall hkEvalTacticsSubs(uintptr_t aiMgr, uint8_t evalFlags) {
        if (Config::EnableBetterAISubs && aiMgr != 0) {
            char isHuman  = *reinterpret_cast<char*>(aiMgr + OFF_AIMGR_IS_HUMAN);
            char subsLeft = *reinterpret_cast<char*>(aiMgr + OFF_AIMGR_SUBS_LEFT);

            if (isHuman == 0 && subsLeft > 0) {
                uintptr_t match = *reinterpret_cast<uintptr_t*>(aiMgr + OFF_AIMGR_MATCH);
                uintptr_t team  = *reinterpret_cast<uintptr_t*>(aiMgr + OFF_AIMGR_TEAM);

                if (match != 0 && team != 0) {
                    int currentTick = *reinterpret_cast<int*>(match + OFF_MATCH_TICK);
                    int minute      = currentTick / 480;

                    if (minute >= Config::AISubMinMinute) {
                        char squadCount = *reinterpret_cast<char*>(team + OFF_TEAM_SQUAD_COUNT);
                        auto* players   = reinterpret_cast<uintptr_t*>(team + OFF_TEAM_PLAYERS);

                        bool needsSub = false;
                        int condThreshold   = Config::AISubConditionPercent * 100; // e.g. 66 -> 6600
                        int ratingThreshold = Config::AISubPoorRating;             // e.g. 5800 (5.8)

                        for (int i = 0; i < squadCount && i < 25; ++i) {
                            uintptr_t p = players[i];
                            if (p == 0) continue;

                            char status     = *reinterpret_cast<char*>(p + OFF_PLAYER_STATUS);
                            uint8_t flags   = *reinterpret_cast<uint8_t*>(p + OFF_PLAYER_ROLE_FLAGS);
                            bool isGK       = (flags & 0x01) != 0;

                            // Only check active outfield starters
                            if (status == 1 && !isGK) {
                                int liveCond = GetLiveCondition(p);
                                int rating   = *reinterpret_cast<int*>(p + OFF_PLAYER_RATING);

                                if (liveCond < condThreshold || (minute >= 60 && rating < ratingThreshold)) {
                                    needsSub = true;
                                    break;
                                }
                            }
                        }

                        if (needsSub) {
                            // Vanilla cooldown is (100 - minute) * 120 ticks (up to 5,400 ticks = 11+ mins).
                            // Cap cooldown to 960 ticks (2 minutes) so AI acts promptly at the next stoppage.
                            int lastEval = *reinterpret_cast<int*>(aiMgr + OFF_AIMGR_LAST_EVAL);
                            constexpr int MAX_COOLDOWN_TICKS = 960;
                            if (currentTick - lastEval >= MAX_COOLDOWN_TICKS) {
                                *reinterpret_cast<int*>(aiMgr + OFF_AIMGR_LAST_EVAL) = currentTick - 6000;
                            }
                        }
                    }
                }
            }
        }

        oEvalTacticsSubs(aiMgr, evalFlags);
    }

    // -------------------------------------------------------------------------
    // Hook 2: MATCH_PLAYER::eval_suitability (0x00A4BEC0)
    // Applies a progressive fatigue penalty during AI sub-off candidate ranking
    // (evalFlags & 0x4000000) so tired starters are replaced ahead of fresh ones.
    // -------------------------------------------------------------------------
    int __fastcall hkEvalSuitability(
        uintptr_t player, uintptr_t edx,
        uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4,
        uint32_t a5, uint32_t a6, uint32_t a7, uint32_t a8, uint32_t a9)
    {
        int score = oEvalSuitability(player, edx, a1, a2, a3, a4, a5, a6, a7, a8, a9);

        // a2 is evalFlags; bit 0x4000000 indicates AI manager ranking active players to sub off
        if (Config::EnableBetterAISubs && player != 0 && (a2 & 0x4000000U) != 0) {
            uint8_t flags = *reinterpret_cast<uint8_t*>(player + OFF_PLAYER_ROLE_FLAGS);
            bool isGK     = (flags & 0x01) != 0;

            if (!isGK) {
                int liveCond = GetLiveCondition(player); // 0..10000
                // Vanilla only penalizes heavily below 3750 (37.5%).
                // Start penalizing progressively below 6800 (68.0%).
                if (liveCond < 6800) {
                    int deficit = 6800 - liveCond; // up to ~3000+
                    score -= (deficit * 2);
                }
            }
        }

        return score;
    }

    // -------------------------------------------------------------------------
    // Hook 3: MATCH_MANAGER::load_tactics (0x00A75E00) & load_formation (0x0084E370)
    // Prevents AI managers from switching to the overpowered 4-2-4 (ID 2) or
    // 3-4-3 (ID 4) panic formations late in matches unless that was already their
    // preferred base formation.
    // -------------------------------------------------------------------------
    void __fastcall hkLoadTactics(uintptr_t aiMgr) {
        g_currentLoadTacticsMgr = aiMgr;
        oLoadTactics(aiMgr);
        g_currentLoadTacticsMgr = 0;
    }

    char __fastcall hkLoadFormation(uintptr_t thisPtr, uintptr_t edx, char formationId, uint16_t version) {
        if (Config::BlockAIPanicFormations && g_currentLoadTacticsMgr != 0) {
            char isHuman = *reinterpret_cast<char*>(g_currentLoadTacticsMgr + OFF_AIMGR_IS_HUMAN);

            if (isHuman == 0 && (formationId == 2 || formationId == 4)) {
                char prefForm = *reinterpret_cast<char*>(g_currentLoadTacticsMgr + OFF_AIMGR_PREF_FORM);
                char attForm  = *reinterpret_cast<char*>(g_currentLoadTacticsMgr + OFF_AIMGR_ATT_FORM);

                // Only block if the manager's natural preferred formation isn't 4-2-4 or 3-4-3
                if (prefForm != 2 && prefForm != 4) {
                    if (attForm > 0 && attForm != 2 && attForm != 4) {
                        formationId = attForm;
                    } else if (prefForm > 0 && prefForm != 2 && prefForm != 4) {
                        formationId = prefForm;
                    } else {
                        formationId = 9; // Balanced 4-3-3 / attacking 4-4-2 fallback
                    }
                    *reinterpret_cast<char*>(g_currentLoadTacticsMgr + OFF_AIMGR_ACTIVE_FORM) = formationId;
                }
            }
        }

        return oLoadFormation(thisPtr, edx, formationId, version);
    }

    // -------------------------------------------------------------------------
    // Hook 4: MATCH_PLAYER::apply_event_rating (0x00A4FAA0)
    // Balances match rating progression for Goalkeepers and defensive players
    // without touching negative penalties or mentality confidence logic.
    // -------------------------------------------------------------------------
    void __fastcall hkApplyRating(uintptr_t player, uintptr_t edx, int delta) {
        if (Config::EnableRatingBalance && player != 0 && delta > 0) {
            uint8_t flags = *reinterpret_cast<uint8_t*>(player + OFF_PLAYER_ROLE_FLAGS);
            bool isGK     = (flags & 0x01) != 0;
            char slot     = *reinterpret_cast<char*>(player + OFF_PLAYER_SLOT);

            if (isGK && Config::GKPositiveRatingBoostPct > 0) {
                delta += (delta * Config::GKPositiveRatingBoostPct) / 100;
            } else if (!isGK && slot >= 1 && slot <= 5 && Config::DefPositiveRatingBoostPct > 0) {
                // Slots 1..4 are defenders, slot 5 is typically DM/defensive mid
                delta += (delta * Config::DefPositiveRatingBoostPct) / 100;
            }
        }

        oApplyRating(player, edx, delta);
    }

} // namespace

namespace MatchAI {

    bool InstallHooks() {
        if (MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_EVAL_TACTICS_SUBS),
                          reinterpret_cast<LPVOID>(&hkEvalTacticsSubs),
                          reinterpret_cast<LPVOID*>(&oEvalTacticsSubs)) != MH_OK) {
            return false;
        }

        if (MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_EVAL_SUITABILITY),
                          reinterpret_cast<LPVOID>(&hkEvalSuitability),
                          reinterpret_cast<LPVOID*>(&oEvalSuitability)) != MH_OK) {
            return false;
        }

        if (MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_LOAD_TACTICS),
                          reinterpret_cast<LPVOID>(&hkLoadTactics),
                          reinterpret_cast<LPVOID*>(&oLoadTactics)) != MH_OK) {
            return false;
        }

        if (MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_LOAD_FORMATION_PRESET),
                          reinterpret_cast<LPVOID>(&hkLoadFormation),
                          reinterpret_cast<LPVOID*>(&oLoadFormation)) != MH_OK) {
            return false;
        }

        if (MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_APPLY_EVENT_RATING),
                          reinterpret_cast<LPVOID>(&hkApplyRating),
                          reinterpret_cast<LPVOID*>(&oApplyRating)) != MH_OK) {
            return false;
        }

        return true;
    }

    void RemoveHooks() {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_APPLY_EVENT_RATING));
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_LOAD_FORMATION_PRESET));
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_LOAD_TACTICS));
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_EVAL_SUITABILITY));
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_EVAL_TACTICS_SUBS));
    }

} // namespace MatchAI
