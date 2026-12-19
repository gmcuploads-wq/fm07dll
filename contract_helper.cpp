#include "contract_helper.h"
#include "config.h"
#include "MinHook.h"
#include <cstdint>

namespace {

constexpr uintptr_t ADDR_PROCESS_PERSON_CONTRACT  = 0x00755FB0; // void __thiscall(CONTRACT_MANAGER*, void* person, void** pContract, uint8_t* outHandled)
constexpr uintptr_t ADDR_RELEASE_EXPIRED_CONTRACT = 0x0074E320; // void __cdecl(void* person, void** pContract)
constexpr uintptr_t ADDR_GET_CONTRACT_EXPIRY_DATE = 0x005C55D0; // void __thiscall(void* contract, FMDate* outDate)

constexpr uintptr_t ADDR_CURRENT_DAY_OF_YEAR      = 0x0183FFD8; // int16_t
constexpr uintptr_t ADDR_CURRENT_YEAR             = 0x0183FFDA; // uint16_t

constexpr uint16_t SENTINEL_ROLLING_YEAR          = 0x076C;     // 1900 = Month-to-Month / Rolling

#pragma pack(push, 1)
struct FMDate {
    uint32_t vtable;
    int16_t  dayOfYear;
    uint16_t year;
};
#pragma pack(pop)

using ProcessPersonContract_t  = void(__fastcall*)(void* thisPtr, void* edx, void* person, void** pContract, uint8_t* outHandled);
using ReleaseExpiredContract_t = void(__cdecl*)(void* person, void** pContract);
using GetContractExpiryDate_t  = void(__thiscall*)(void* contract, FMDate* outDate);

ProcessPersonContract_t oProcessPersonContract   = nullptr;
auto fnReleaseExpiredContract = reinterpret_cast<ReleaseExpiredContract_t>(ADDR_RELEASE_EXPIRED_CONTRACT);
auto fnGetContractExpiryDate  = reinterpret_cast<GetContractExpiryDate_t>(ADDR_GET_CONTRACT_EXPIRY_DATE);

inline void* GetPersonBaseSubobject(void* person) {
    uintptr_t p     = reinterpret_cast<uintptr_t>(person);
    uintptr_t vbptr = *reinterpret_cast<uintptr_t*>(p + 4);
    int32_t offset  = *reinterpret_cast<int32_t*>(vbptr + 4);
    return reinterpret_cast<void*>(p + 4 + offset);
}

inline void* PersonGetPlayer(void* person) {
    void* baseObj     = GetPersonBaseSubobject(person);
    uintptr_t* vtable = *reinterpret_cast<uintptr_t**>(baseObj);
    using GetPlayer_t = void*(__thiscall*)(void*);
    return reinterpret_cast<GetPlayer_t>(vtable[0x290 / 4])(baseObj);
}

inline bool PersonIsHuman(void* person) {
    void* baseObj     = GetPersonBaseSubobject(person);
    uintptr_t* vtable = *reinterpret_cast<uintptr_t**>(baseObj);
    using IsHuman_t   = char(__thiscall*)(void*);
    return reinterpret_cast<IsHuman_t>(vtable[0x60 / 4])(baseObj) != 0;
}

inline bool IsDateExpired(const FMDate& expiry) {
    if (expiry.year == SENTINEL_ROLLING_YEAR || expiry.year < 1901) {
        return false; // Already rolling / infinite contract
    }
    const uint16_t curYear = *reinterpret_cast<const uint16_t*>(ADDR_CURRENT_YEAR);
    const int16_t  curDay  = *reinterpret_cast<const int16_t*>(ADDR_CURRENT_DAY_OF_YEAR);

    if (expiry.year < curYear) return true;
    if (expiry.year > curYear) return false;
    return expiry.dayOfYear <= curDay;
}

void __fastcall Hook_ProcessPersonContract(void* thisPtr, void* edx, void* person, void** pContract, uint8_t* outHandled) {
    if (g_Config.ForceContractExpiryRelease && person != nullptr && pContract != nullptr && *pContract != nullptr) {
        void* contract = *pContract;
        void* employer = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(contract) + 0x08);

        if (employer != nullptr && PersonGetPlayer(person) == nullptr) {
            const bool isHuman = PersonIsHuman(person);
            if (!isHuman || g_Config.ApplyContractExpiryToHuman) {
                FMDate expiry{};
                fnGetContractExpiryDate(contract, &expiry);

                if (IsDateExpired(expiry)) {
                    fnReleaseExpiredContract(person, pContract);
                    if (*pContract == nullptr && outHandled != nullptr) {
                        *outHandled = 1;
                        return;
                    }
                }
            }
        }
    }

    oProcessPersonContract(thisPtr, edx, person, pContract, outHandled);
}

} // namespace

void InitContractHelperHooks() {
    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_PROCESS_PERSON_CONTRACT),
        reinterpret_cast<LPVOID>(&Hook_ProcessPersonContract),
        reinterpret_cast<LPVOID*>(&oProcessPersonContract)
    );
}

void RemoveContractHelperHooks() {
    if (oProcessPersonContract != nullptr) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_PROCESS_PERSON_CONTRACT));
        oProcessPersonContract = nullptr;
    }
}
