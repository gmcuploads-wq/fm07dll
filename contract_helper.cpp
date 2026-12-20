#include "contract_helper.h"
#include "config.h"
#include "MinHook.h"
#include <windows.h>
#include <cstdint>

namespace {

constexpr uintptr_t ADDR_PROCESS_PERSON_CONTRACT  = 0x00755FB0; // void __thiscall(CONTRACT_MANAGER*, void* person, void** pContract, uint8_t* outHandled)
constexpr uintptr_t ADDR_RELEASE_EXPIRED_CONTRACT = 0x0074E320; // void __cdecl(void* person, void** pContract)
constexpr uintptr_t ADDR_GET_CONTRACT_EXPIRY_DATE = 0x005C55D0; // void __thiscall(void* contract, FMDate* outDate)

constexpr uintptr_t ADDR_CURRENT_DATE_STRUCT      = 0x0183FFD4; // Global live FMDate instance (vtable at +0x00)
constexpr uintptr_t ADDR_CURRENT_DAY_OF_YEAR      = 0x0183FFD8; // int16_t
constexpr uintptr_t ADDR_CURRENT_YEAR             = 0x0183FFDA; // uint16_t

constexpr uint16_t SENTINEL_ROLLING_YEAR          = 0x076C;     // 1900 = Month-to-Month / Rolling

#pragma pack(push, 1)
struct FMDate {
    uint32_t vtable;
    int16_t  dayOfYear;
    uint16_t year;
    uint8_t  pad[16]; // Guard against larger SI_Date layouts on the stack
};
#pragma pack(pop)

using ProcessPersonContract_t  = void(__fastcall*)(void* thisPtr, void* edx, void* person, void** pContract, uint8_t* outHandled);
using ReleaseExpiredContract_t = void(__cdecl*)(void* person, void** pContract);
using GetContractExpiryDate_t  = void(__thiscall*)(void* contract, FMDate* outDate);

ProcessPersonContract_t oProcessPersonContract   = nullptr;
auto fnReleaseExpiredContract = reinterpret_cast<ReleaseExpiredContract_t>(ADDR_RELEASE_EXPIRED_CONTRACT);
auto fnGetContractExpiryDate  = reinterpret_cast<GetContractExpiryDate_t>(ADDR_GET_CONTRACT_EXPIRY_DATE);

bool IsReadableMemory(const void* ptr, size_t size) {
    uintptr_t addr = reinterpret_cast<uintptr_t>(ptr);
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

inline void* GetPersonBaseSubobject(void* person) {
    if (!IsReadableMemory(person, 8)) return nullptr;

    uintptr_t p     = reinterpret_cast<uintptr_t>(person);
    uintptr_t vbptr = *reinterpret_cast<uintptr_t*>(p + 4);
    if (!IsReadableMemory(reinterpret_cast<void*>(vbptr), 8)) return nullptr;

    int32_t offset  = *reinterpret_cast<int32_t*>(vbptr + 4);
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

    using GetPlayer_t = void*(__thiscall*)(void*);
    return reinterpret_cast<GetPlayer_t>(vtable[0x290 / 4])(baseObj);
}

inline bool PersonIsHuman(void* person) {
    void* baseObj = GetPersonBaseSubobject(person);
    if (!baseObj) return false;

    uintptr_t* vtable = *reinterpret_cast<uintptr_t**>(baseObj);
    if (!IsReadableMemory(vtable, 0x64)) return false;

    using IsHuman_t = char(__thiscall*)(void*);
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

static void LogContractStep(const char* msg) {
    HANDLE h = CreateFileA("fm07_contract_debug.log", FILE_APPEND_DATA, FILE_SHARE_READ,
                           nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD w = 0;
        WriteFile(h, msg, static_cast<DWORD>(lstrlenA(msg)), &w, nullptr);
        FlushFileBuffers(h);
        CloseHandle(h);
    }
}

void __fastcall Hook_ProcessPersonContract(void* thisPtr, void* edx, void* person, void** pContract, uint8_t* outHandled) {
    if (g_Config.ForceContractExpiryRelease &&
        IsReadableMemory(person, 8) &&
        IsReadableMemory(pContract, sizeof(void*)) &&
        IsReadableMemory(*pContract, 0x18))
    {
        uint8_t* contractBytes = reinterpret_cast<uint8_t*>(*pContract);
        void* employer = *reinterpret_cast<void**>(contractBytes + 0x08);

        if (employer != nullptr && PersonGetPlayer(person) == nullptr) {
            const bool isHuman = PersonIsHuman(person);
            if (!isHuman || g_Config.ApplyContractExpiryToHuman) {
                int16_t  expDay  = *reinterpret_cast<int16_t*>(contractBytes + 0x14);
                uint16_t expYear = *reinterpret_cast<uint16_t*>(contractBytes + 0x16);

                const uint16_t curYear = *reinterpret_cast<const uint16_t*>(ADDR_CURRENT_YEAR);
                const int16_t  curDay  = *reinterpret_cast<const int16_t*>(ADDR_CURRENT_DAY_OF_YEAR);

                bool expired = (expYear != SENTINEL_ROLLING_YEAR && expYear >= 1901) &&
                               (expYear < curYear || (expYear == curYear && expDay <= curDay));

                if (expired) {
                    char buf[160];
                    wsprintfA(buf, "Releasing person=%p base=%p contract=%p exp=%d/%u cur=%d/%u\r\n",
                              person, GetPersonBaseSubobject(person), *pContract,
                              (int)expDay, (unsigned)expYear, (int)curDay, (unsigned)curYear);
                    LogContractStep(buf);

                    fnReleaseExpiredContract(person, pContract);

                    LogContractStep("ReleaseExpiredContract returned OK\r\n");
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
