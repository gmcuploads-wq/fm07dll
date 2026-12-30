#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "contract_helper.h"
#include "config.h"
#include "MinHook.h"
#include <windows.h>
#include <cstdint>

namespace {

constexpr uintptr_t ADDR_PROCESS_PERSON_CONTRACT  = 0x00755FB0; // void __thiscall(CONTRACT_MANAGER*, void* person, void** pContract, uint8_t* outHandled)
constexpr uintptr_t ADDR_RELEASE_EXPIRED_CONTRACT = 0x0074E320; // void __cdecl(void* person, void** pContract, int mode)
constexpr uintptr_t ADDR_CLUB_GET_MANAGER         = 0x00B4DE50; // void* __thiscall(CLUB*, char recursiveFallback)

constexpr uintptr_t ADDR_CURRENT_DAY_OF_YEAR      = 0x0183FFD8; // int16_t
constexpr uintptr_t ADDR_CURRENT_YEAR             = 0x0183FFDA; // uint16_t
constexpr uint16_t  SENTINEL_ROLLING_YEAR         = 0x076C;     // 1900 = Month-to-Month / Rolling

using ProcessPersonContract_t  = void(__fastcall*)(void* thisPtr, void* edx, void* person, void** pContract, uint8_t* outHandled);
using ReleaseExpiredContract_t = void(__cdecl*)(void* person, void** pContract);
using ClubGetManager_t         = void*(__fastcall*)(void* thisPtr, void* edx, char recursiveFallback);

ProcessPersonContract_t oProcessPersonContract   = nullptr;
ClubGetManager_t        oClubGetManager          = nullptr;
auto fnReleaseExpiredContract = reinterpret_cast<ReleaseExpiredContract_t>(ADDR_RELEASE_EXPIRED_CONTRACT);

inline bool IsReadableMemory(const void* ptr, size_t size) {
    uintptr_t addr = reinterpret_cast<uintptr_t>(ptr);
    return (addr >= 0x00100000 && addr <= 0x7FFEFFFF && size > 0 && addr <= UINTPTR_MAX - size);
}

inline void* GetPersonBaseSubobject(void* person) {
    if (!IsReadableMemory(person, 8)) return nullptr;

    uintptr_t p     = reinterpret_cast<uintptr_t>(person);
    uintptr_t vbptr = *reinterpret_cast<uintptr_t*>(p + 4);
    if (!IsReadableMemory(reinterpret_cast<void*>(vbptr), 8)) return nullptr;

    int32_t offset = *reinterpret_cast<int32_t*>(vbptr + 4);
    if (offset < 0 || offset > 0x2000) return nullptr;

    void* baseObj = reinterpret_cast<void*>(p + 4 + offset);
    if (!IsReadableMemory(baseObj, 8)) return nullptr;
    return baseObj;
}

inline void* PersonGetPlayer(void* person) {
    void* baseObj = GetPersonBaseSubobject(person);
    if (!baseObj) return nullptr;

    uintptr_t* vtable = *reinterpret_cast<uintptr_t**>(baseObj);
    if (!IsReadableMemory(vtable, 0x294)) return nullptr;

    uintptr_t fnAddr = vtable[0x290 / 4];
    if (fnAddr < 0x00400000 || fnAddr > 0x01800000) {
        return nullptr;
    }

    using GetPlayer_t = void*(__thiscall*)(void*);
    return reinterpret_cast<GetPlayer_t>(fnAddr)(baseObj);
}

inline bool PersonIsHuman(void* person) {
    void* baseObj = GetPersonBaseSubobject(person);
    if (!baseObj) return false;

    uintptr_t* vtable = *reinterpret_cast<uintptr_t**>(baseObj);
    if (!IsReadableMemory(vtable, 0x64)) return false;

    uintptr_t fnAddr = vtable[0x60 / 4];
    if (fnAddr < 0x00400000 || fnAddr > 0x01800000) {
        return false;
    }

    using IsHuman_t = char(__thiscall*)(void*);
    return reinterpret_cast<IsHuman_t>(fnAddr)(baseObj) != 0;
}

void* __fastcall Hook_ClubGetManager(void* thisPtr, void* edx, char recursiveFallback) {
    if (!IsReadableMemory(thisPtr, 0x74)) {
        return nullptr;
    }

    uintptr_t subObj = *reinterpret_cast<uintptr_t*>(reinterpret_cast<uintptr_t>(thisPtr) + 0x38);
    if (!IsReadableMemory(reinterpret_cast<void*>(subObj), 0x70)) {
        return *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(thisPtr) + 0x70);
    }

    return oClubGetManager(thisPtr, edx, recursiveFallback);
}

inline void* PersonGetNonPlayer(void* person) {
    void* baseObj = GetPersonBaseSubobject(person);
    if (!baseObj) return nullptr;

    uintptr_t* vtable = *reinterpret_cast<uintptr_t**>(baseObj);
    if (!IsReadableMemory(vtable, 0x28C)) return nullptr;

    uintptr_t fnAddr = vtable[0x288 / 4];
    if (fnAddr < 0x00400000 || fnAddr > 0x01800000) {
        return nullptr;
    }

    using GetNonPlayer_t = void*(__thiscall*)(void*);
    return reinterpret_cast<GetNonPlayer_t>(fnAddr)(baseObj);
}

inline bool PersonCanReleaseContract(void* person, void* employer) {
    if (!employer) return true;
    void* nonPlayer = PersonGetNonPlayer(person);
    if (!nonPlayer) return true;

    void* npBase = GetPersonBaseSubobject(nonPlayer);
    if (!npBase) return false;

    uintptr_t* vtable = *reinterpret_cast<uintptr_t**>(npBase);
    if (!IsReadableMemory(vtable, 0x150)) return false;

    uintptr_t fnAddr = vtable[0x14C / 4];
    if (fnAddr < 0x00400000 || fnAddr > 0x01800000) {
        return false;
    }

    using CheckBusy_t = int(__thiscall*)(void*, void*, int, int, int);
    return reinterpret_cast<CheckBusy_t>(fnAddr)(npBase, employer, 0, 0, 0) == 0;
}


void __fastcall Hook_ProcessPersonContract(void* thisPtr, void* edx, void* person, void** pContract, uint8_t* outHandled) {
    if (g_Config.ForceContractExpiryRelease &&
        thisPtr != nullptr &&
        IsReadableMemory(person, 8) &&
        IsReadableMemory(pContract, sizeof(void*)) &&
        IsReadableMemory(*pContract, 0x48))
    {
        uint8_t* contractBytes = reinterpret_cast<uint8_t*>(*pContract);
        int16_t  expDay        = *reinterpret_cast<int16_t*>(contractBytes + 0x14);
        uint16_t expYear       = *reinterpret_cast<uint16_t*>(contractBytes + 0x16);

        const uint16_t curYear = *reinterpret_cast<const uint16_t*>(ADDR_CURRENT_YEAR);
        const int16_t  curDay  = *reinterpret_cast<const int16_t*>(ADDR_CURRENT_DAY_OF_YEAR);

        bool expired = (expYear != SENTINEL_ROLLING_YEAR && expYear >= 1901) &&
                       (expYear < curYear || (expYear == curYear && expDay <= curDay));

        if (expired) {
            void*   employer = *reinterpret_cast<void**>(contractBytes + 0x08);
            uint8_t flags27  = *(contractBytes + 0x27);
            uint8_t state46  = *(contractBytes + 0x46);
            uint8_t state47  = *(contractBytes + 0x47);

            if (employer != nullptr &&
                (flags27 & 0x20) == 0 &&
                state46 == 0 &&
                state47 == 0 &&
                PersonGetPlayer(person) == nullptr &&
                PersonCanReleaseContract(person, employer))
            {
                const bool isHuman = PersonIsHuman(person);
                if (!isHuman || g_Config.ApplyContractExpiryToHuman) {
                    fnReleaseExpiredContract(person, pContract);
                    // Path A (LAB_0074e88c) frees *pContract without setting *pContract = nullptr.
                    // Zero it explicitly so CONTRACT_MANAGER unlinks the slot, and return immediately
                    // just like vanilla FUN_00755fb0 (0x007564E0) so we never fall through on a freed contract.
                    *pContract = nullptr;
                    return;
                }
            }
        }
    }

    oProcessPersonContract(thisPtr, edx, person, pContract, outHandled);
}

} // namespace

void InitContractHelperHooks() {
    if (!g_Config.ForceContractExpiryRelease) {
        return;
    }

    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_PROCESS_PERSON_CONTRACT),
        reinterpret_cast<LPVOID>(&Hook_ProcessPersonContract),
        reinterpret_cast<LPVOID*>(&oProcessPersonContract)
    );
    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_CLUB_GET_MANAGER),
        reinterpret_cast<LPVOID>(&Hook_ClubGetManager),
        reinterpret_cast<LPVOID*>(&oClubGetManager)
    );
}

void RemoveContractHelperHooks() {
    if (oProcessPersonContract != nullptr) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_PROCESS_PERSON_CONTRACT));
        oProcessPersonContract = nullptr;
    }
    if (oClubGetManager != nullptr) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_CLUB_GET_MANAGER));
        oClubGetManager = nullptr;
    }
}
