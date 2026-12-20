#include "training_helper.h"
#include "config.h"
#include "MinHook.h"
#include <cstdint>
#include <windows.h>

static constexpr uintptr_t ADDR_EVALUATE_TRAINING_HAPPINESS = 0x0086BC80;
static constexpr uintptr_t ADDR_GET_PLAYER_HAPPINESS_ENTRY  = 0x00B7F520;

// FUN_0086bc80: __stdcall uint32_t evaluate_training_happiness(int player, int training_info)
// Confirmed RET 0x8 at 0x0086bfdf (callee cleans 8 bytes of stack arguments; ECX is unused).
typedef uint32_t (__fastcall* EvaluateTrainingHappiness_t)(void* thisPtr, void* edx, int player, int training_info);
static uint32_t __fastcall Hooked_EvaluateTrainingHappiness(void* thisPtr, void* edx, int player, int training_info)

// FUN_00b7f520: __thiscall int* PERSON::GetHappinessEntry(uint8_t type, int target_id)
typedef uintptr_t (__thiscall* GetPlayerHappinessEntry_t)(uintptr_t person_base, uint8_t type, int target_id);
static const GetPlayerHappinessEntry_t GetPlayerHappinessEntry =
    reinterpret_cast<GetPlayerHappinessEntry_t>(ADDR_GET_PLAYER_HAPPINESS_ENTRY);

static inline bool IsPositiveTrainingEnum(uint8_t concern_id)
{
    return concern_id == 0x00 || concern_id == 0x04 || concern_id == 0x0D;
}

static inline uintptr_t ResolvePersonBase(uintptr_t player)
{
    if (player == 0) return 0;
    uintptr_t vbptr = *reinterpret_cast<uintptr_t*>(player + 4);
    if (vbptr == 0) return 0;
    // Exact instruction at 0x0086bf7f: MOV EDX, [ECX + 0x8]; LEA ECX, [EDX + ESI + 0x4]
    int32_t vb_offset = *reinterpret_cast<int32_t*>(vbptr + 8);
    return player + 4 + static_cast<uintptr_t>(vb_offset);
}

static uint32_t __stdcall Hooked_EvaluateTrainingHappiness(int player, int training_info)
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
    uintptr_t person_base = ResolvePersonBase(static_cast<uintptr_t>(player));
    if (person_base != 0) {
        uintptr_t entry = GetPlayerHappinessEntry(person_base, 0x47, 0);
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
