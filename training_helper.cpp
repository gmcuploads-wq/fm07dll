#include "training_helper.h"
#include "config.h"
#include "MinHook.h"
#include <cstdint>
#include <windows.h>

static constexpr uintptr_t ADDR_EVALUATE_TRAINING_HAPPINESS = 0x0086BC80;
static constexpr uintptr_t ADDR_GET_PLAYER_HAPPINESS_ENTRY  = 0x00B7F520;

typedef uint32_t (__cdecl* EvaluateTrainingHappiness_t)(int player, int training_info);
static EvaluateTrainingHappiness_t OrigEvaluateTrainingHappiness = nullptr;

typedef uintptr_t (__thiscall* GetPlayerHappinessEntry_t)(uintptr_t player, uint8_t type, int target_id);
static const GetPlayerHappinessEntry_t GetPlayerHappinessEntry =
    reinterpret_cast<GetPlayerHappinessEntry_t>(ADDR_GET_PLAYER_HAPPINESS_ENTRY);

static inline bool IsPositiveTrainingEnum(uint8_t concern_id)
{
    return concern_id == 0x00 || concern_id == 0x04 || concern_id == 0x0D;
}

static uint32_t __cdecl Hooked_EvaluateTrainingHappiness(int player, int training_info)
{
    uint32_t ret = OrigEvaluateTrainingHappiness(player, training_info);

    if (!g_Config.DisableNegativeTrainingEffects || player == 0) {
        return ret;
    }

    int8_t level = static_cast<int8_t>(ret & 0xFF);
    if (level < 0) {
        ret &= 0xFFFFFF00u;
    }

    uintptr_t entry = GetPlayerHappinessEntry(static_cast<uintptr_t>(player), 0x47, 0);
    if (entry != 0) {
        int8_t* stored_level = reinterpret_cast<int8_t*>(entry + 6);
        uint8_t* stored_enum = reinterpret_cast<uint8_t*>(entry + 7);

        if (*stored_level < 0) {
            *stored_level = 0;
        }
        if (!IsPositiveTrainingEnum(*stored_enum)) {
            *stored_enum = 0x00;
        }
    }

    return ret;
}

void InitTrainingHelperHooks()
{
    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_EVALUATE_TRAINING_HAPPINESS),
        reinterpret_cast<LPVOID>(&Hooked_EvaluateTrainingHappiness),
        reinterpret_cast<LPVOID*>(&OrigEvaluateTrainingHappiness)
    );
}

void RemoveTrainingHelperHooks()
{
    MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_EVALUATE_TRAINING_HAPPINESS));
}
