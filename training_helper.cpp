#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "training_helper.h"
#include "config.h"
#include "MinHook.h"
#include <algorithm>
#include <cstdint>
#include <windows.h>

namespace {

constexpr uintptr_t ADDR_EVALUATE_TRAINING_HAPPINESS = 0x0086BC80;
constexpr uintptr_t ADDR_GET_PLAYER_HAPPINESS_ENTRY  = 0x00B7F520;

// Position training & decay addresses inside TRAINING_MANAGER::update_player (0x0086D2B0)
constexpr uintptr_t ADDR_POS_GAIN_HOOK  = 0x0086D98A; // 7 bytes: 0F BF 46 0A 99 33 C2
constexpr uintptr_t ADDR_POS_GAIN_EXIT  = 0x0086DA04;
constexpr uintptr_t ADDR_POS_DECAY_HOOK = 0x0086D9D0; // 8 bytes: 7D 32 0F BF C0 99 33 C2
constexpr uintptr_t ADDR_RNG_FUNC       = 0x00DCEDB0;
constexpr uintptr_t ADDR_RNG_CTX        = 0x01842338;

// FUN_0086bc80: __stdcall uint32_t evaluate_training_happiness(int player, int training_info)
// Confirmed RET 0x8 at 0x0086bfdf (callee cleans 8 bytes of stack arguments; ECX is unused).
using EvaluateTrainingHappiness_t = uint32_t(__stdcall*)(int player, int training_info);
EvaluateTrainingHappiness_t OrigEvaluateTrainingHappiness = nullptr;

// FUN_00b7f520: __thiscall uintptr_t PERSON::GetHappinessEntry(uint8_t type, int target_id)
using GetPlayerHappinessEntry_t = uintptr_t(__thiscall*)(uintptr_t person_base, uint8_t type, int target_id);
const GetPlayerHappinessEntry_t GetPlayerHappinessEntry =
    reinterpret_cast<GetPlayerHappinessEntry_t>(ADDR_GET_PLAYER_HAPPINESS_ENTRY);

// FUN_00dcedb0: __thiscall int RNG::NextInt(int max_exclusive)
using RngNextInt_t = int(__thiscall*)(void* rng_ctx, int max_exclusive);
const RngNextInt_t RngNextInt = reinterpret_cast<RngNextInt_t>(ADDR_RNG_FUNC);

bool g_PosGainHookCreated  = false;
bool g_PosDecayHookCreated = false;

bool IsReadablePtr(uintptr_t addr, size_t size)
{
    if (addr < 0x10000 || addr > 0x7FFEFFFF || size == 0 || addr > UINTPTR_MAX - size) {
        return false;
    }

    uintptr_t cur = addr;
    uintptr_t end = addr + size;
    while (cur < end) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(reinterpret_cast<const void*>(cur), &mbi, sizeof(mbi)) == 0) {
            return false;
        }
        if (mbi.State != MEM_COMMIT) {
            return false;
        }

        DWORD prot = mbi.Protect & 0xFF;
        bool readable = (prot == PAGE_READONLY || prot == PAGE_READWRITE ||
                         prot == PAGE_WRITECOPY || prot == PAGE_EXECUTE_READ ||
                         prot == PAGE_EXECUTE_READWRITE || prot == PAGE_EXECUTE_WRITECOPY);
        if (!readable) {
            return false;
        }

        uintptr_t regionEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (regionEnd <= cur) {
            return false;
        }
        cur = regionEnd;
    }
    return true;
}

inline bool IsPositiveTrainingEnum(uint8_t concern_id)
{
    return concern_id == 0x00 || concern_id == 0x04 || concern_id == 0x0D;
}

inline uintptr_t ResolvePersonBase(uintptr_t player)
{
    if (!IsReadablePtr(player, 8)) return 0;

    uintptr_t vbptr = *reinterpret_cast<uintptr_t*>(player + 4);
    if (!IsReadablePtr(vbptr, 12)) return 0;

    // Exact instruction at 0x0086bf7f: MOV EDX, [ECX + 0x8]; LEA ECX, [EDX + ESI + 0x4]
    int32_t vb_offset = *reinterpret_cast<int32_t*>(vbptr + 8);
    if (vb_offset <= 0 || vb_offset > 0x2000) return 0;

    uintptr_t person_base = player + 4 + static_cast<uintptr_t>(vb_offset);
    if (!IsReadablePtr(person_base, 0x20)) return 0;

    return person_base;
}

uint32_t __stdcall Hooked_EvaluateTrainingHappiness(int player, int training_info)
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
        if (IsReadablePtr(entry, 8)) {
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

void __stdcall ProcessFastPositionGain(uintptr_t pos_entry_addr, uint16_t force_flag)
{
    (void)force_flag;
    if (!IsReadablePtr(pos_entry_addr, 0x0C)) {
        return;
    }

    int16_t counter = *reinterpret_cast<int16_t*>(pos_entry_addr + 0x0A);
    int abs_counter = (counter < 0) ? -static_cast<int>(counter) : static_cast<int>(counter);
    if (abs_counter <= 0) {
        abs_counter = 1;
    }

    int rolls = 1;
    if (g_Config.FastPositionTraining) {
        rolls = std::max(1, std::min(20, g_Config.PositionTrainingMultiplier));
    }

    int8_t rating = *reinterpret_cast<int8_t*>(pos_entry_addr + 0x08);
    constexpr int8_t MAX_POSITION_RATING = 20;

    void* rng_ctx = reinterpret_cast<void*>(ADDR_RNG_CTX);
    for (int i = 0; i < rolls; ++i) {
        if (rating >= MAX_POSITION_RATING) {
            break;
        }
        if (RngNextInt(rng_ctx, abs_counter) < 5) {
            rating += 1;
        }
    }

    *reinterpret_cast<int8_t*>(pos_entry_addr + 0x08) = rating;
}

__declspec(naked) void Hooked_PositionGain()
{
    __asm {
        pushad
        movzx eax, bx
        push eax
        push esi
        call ProcessFastPositionGain
        popad
        mov eax, ADDR_POS_GAIN_EXIT
        jmp eax
    }
}

__declspec(naked) void Hooked_PositionDecay()
{
    __asm {
        mov eax, ADDR_POS_GAIN_EXIT
        jmp eax
    }
}

} // namespace

void InitTrainingHelperHooks()
{
    if (g_Config.DisableNegativeTrainingEffects) {
        MH_CreateHook(
            reinterpret_cast<LPVOID>(ADDR_EVALUATE_TRAINING_HAPPINESS),
            reinterpret_cast<LPVOID>(&Hooked_EvaluateTrainingHappiness),
            reinterpret_cast<LPVOID*>(&OrigEvaluateTrainingHappiness)
        );
    }

    if (g_Config.FastPositionTraining && g_Config.PositionTrainingMultiplier > 1) {
        if (MH_CreateHook(
                reinterpret_cast<LPVOID>(ADDR_POS_GAIN_HOOK),
                reinterpret_cast<LPVOID>(&Hooked_PositionGain),
                nullptr) == MH_OK) {
            g_PosGainHookCreated = true;
        }
    }

    if (g_Config.DisablePositionDecay) {
        if (MH_CreateHook(
                reinterpret_cast<LPVOID>(ADDR_POS_DECAY_HOOK),
                reinterpret_cast<LPVOID>(&Hooked_PositionDecay),
                nullptr) == MH_OK) {
            g_PosDecayHookCreated = true;
        }
    }
}

void RemoveTrainingHelperHooks()
{
    if (OrigEvaluateTrainingHappiness) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_EVALUATE_TRAINING_HAPPINESS));
        OrigEvaluateTrainingHappiness = nullptr;
    }
    if (g_PosGainHookCreated) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_POS_GAIN_HOOK));
        g_PosGainHookCreated = false;
    }
    if (g_PosDecayHookCreated) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_POS_DECAY_HOOK));
        g_PosDecayHookCreated = false;
    }
}
