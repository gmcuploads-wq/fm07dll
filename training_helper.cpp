#include "training_helper.h"
#include "config.h"
#include "MinHook.h"
#include <cstdint>
#include <windows.h>

// FUN_0086bc80: TRAINING_MANAGER::evaluate_training_happiness(PLAYER* player, void* training_info)
// __cdecl: takes (int player, int training_info), returns signed int8 in AL (-100..+100).
typedef uint32_t (__cdecl* EvaluateTrainingHappiness_t)(int player, int training_info);
static EvaluateTrainingHappiness_t OrigEvaluateTrainingHappiness = nullptr;

// FUN_00b7f520: PLAYER::GetHappinessEntry(uint8_t type, int target_id)
// __thiscall: ECX = PLAYER*, stack args = (uint8_t type, int target_id)
typedef uintptr_t (__thiscall* GetPlayerHappinessEntry_t)(uintptr_t player, uint8_t type, int target_id);
static const GetPlayerHappinessEntry_t GetPlayerHappinessEntry =
    reinterpret_cast<GetPlayerHappinessEntry_t>(0x00B7F520);

static inline bool IsPositiveTrainingEnum(uint8_t concern_id)
{
    // 0x00 = "Happy with his training schedule"
    // 0x04 = "Is happy that the club have a dedicated goalkeeping coach"
    // 0x0D = "Is happy that the club have a dedicated fitness coach"
    return concern_id == 0x00 || concern_id == 0x04 || concern_id == 0x0D;
}

static uint32_t __cdecl HookEvaluateTrainingHappiness(int player, int training_info)
{
    uint32_t ret = OrigEvaluateTrainingHappiness(player, training_info);

    if (!g_Config.DisableNegativeTrainingEffects || player == 0) {
        return ret;
    }

    // 1. Clamp negative return score in AL so TRAINING_MANAGER::update_player (0x0086d2b0)
    //    never applies the negative training progression multiplier penalty.
    int8_t level = static_cast<int8_t>(ret & 0xFF);
    if (level < 0) {
        ret &= 0xFFFFFF00u;
    }

    // 2. Sanitize the player's stored Training Happiness record (type 0x47) so neither
    //    the negative happiness level nor any negative concern string (0x01..0x28) persists.
    uintptr_t entry = GetPlayerHappinessEntry(static_cast<uintptr_t>(player), 0x47, 0);
    if (entry != 0) {
        int8_t* stored_level = reinterpret_cast<int8_t*>(entry + 6);
        uint8_t* stored_enum = reinterpret_cast<uint8_t*>(entry + 7);

        if (*stored_level < 0) {
            *stored_level = 0;
        }
        if (!IsPositiveTrainingEnum(*stored_enum)) {
            *stored_enum = 0x00; // "Happy with his training schedule"
        }
    }

    return ret;
}

void InitTrainingHelper()
{
    if (!g_Config.DisableNegativeTrainingEffects) {
        return;
    }

    if (MH_CreateHook(
            reinterpret_cast<void*>(0x0086BC80),
            reinterpret_cast<void*>(&HookEvaluateTrainingHappiness),
            reinterpret_cast<void**>(&OrigEvaluateTrainingHappiness)) == MH_OK) {
        MH_EnableHook(reinterpret_cast<void*>(0x0086BC80));
    }
}
