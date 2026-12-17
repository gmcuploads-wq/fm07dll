#include "board_helper.h"
#include "MinHook.h"
#include <windows.h>
#include <cstdio>
#include <cstdint>
#include <vector>
#include <algorithm>

namespace {

constexpr uintptr_t ADDR_SET_COMP_EXPECTATION = 0x00600980; // __thiscall (void* this, void* comp, uint8_t enumVal)
constexpr uintptr_t ADDR_CLUB_GET_REPUTATION  = 0x00B55D50; // __thiscall int16_t (void* club)
constexpr uintptr_t ADDR_G_DATABASE           = 0x0183FE98;
constexpr uintptr_t ADDR_G_DB_INITIALIZED     = 0x0183FFEC;
constexpr uintptr_t ADDR_G_CURRENT_YEAR       = 0x0183FFDA;

enum LeagueExpectation : uint8_t {
    EXP_WIN_TITLE            = 0,
    EXP_CHALLENGE_TITLE      = 1,
    EXP_TOP_FINISH           = 2,
    EXP_WIN_PROMOTION        = 3,
    EXP_RESPECTABLE_POSITION = 4,
    EXP_RELEGATION_BATTLE    = 5, // +0xF8 == 1 -> "avoid relegation", +0xF8 == 0 -> "fight bravely against relegation"
    EXP_STAY_CLEAR_RELEG     = 6,
    EXP_SAFE_MID_TABLE       = 7,
    EXP_PLAYOFFS             = 8,
    EXP_CONTINENTAL_1        = 10,
    EXP_CONTINENTAL_2        = 11
};

typedef void(__thiscall* SetCompExpectation_t)(void* pThis, void* pComp, uint8_t expectation);
typedef int16_t(__thiscall* ClubGetReputation_t)(void* pClub);

SetCompExpectation_t fpSetCompExpectation = nullptr;
ClubGetReputation_t  fpClubGetReputation  = reinterpret_cast<ClubGetReputation_t>(ADDR_CLUB_GET_REPUTATION);

bool IsReadableMemory(uintptr_t addr, size_t size) {
    if (addr < 0x00010000) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) == 0) return false;
    if (mbi.State != MEM_COMMIT) return false;
    DWORD prot = mbi.Protect & ~(PAGE_GUARD | PAGE_NOCACHE);
    bool readable = (prot == PAGE_READONLY || prot == PAGE_READWRITE ||
                     prot == PAGE_WRITECOPY || prot == PAGE_EXECUTE_READ ||
                     prot == PAGE_EXECUTE_READWRITE || prot == PAGE_EXECUTE_WRITECOPY);
    if (!readable) return false;
    uintptr_t end = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    return (addr + size) <= end;
}

bool IsWritableMemory(uintptr_t addr, size_t size) {
    if (addr < 0x00010000) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) == 0) return false;
    if (mbi.State != MEM_COMMIT) return false;
    DWORD prot = mbi.Protect & ~(PAGE_GUARD | PAGE_NOCACHE);
    bool writable = (prot == PAGE_READWRITE || prot == PAGE_WRITECOPY ||
                     prot == PAGE_EXECUTE_READWRITE || prot == PAGE_EXECUTE_WRITECOPY);
    if (!writable) return false;
    uintptr_t end = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    return (addr + size) <= end;
}

template <typename T>
bool SafeRead(uintptr_t addr, T& out) {
    if (!IsReadableMemory(addr, sizeof(T))) return false;
    out = *reinterpret_cast<const T*>(addr);
    return true;
}

template <typename T>
bool SafeWrite(uintptr_t addr, T val) {
    if (!IsWritableMemory(addr, sizeof(T))) return false;
    *reinterpret_cast<T*>(addr) = val;
    return true;
}

void* GetClubDivision(void* pClub) {
    uintptr_t clubAddr = reinterpret_cast<uintptr_t>(pClub);
    uintptr_t vtable = 0;
    if (!SafeRead(clubAddr, vtable) || !vtable) return nullptr;

    uintptr_t fnAddr = 0;
    if (!SafeRead(vtable + 0x60, fnAddr) || !fnAddr) return nullptr;

    typedef void* (__thiscall* GetDiv_t)(void*);
    return reinterpret_cast<GetDiv_t>(fnAddr)(pClub);
}

bool GetDivisionReputationStats(void* pTargetClub, void* pTargetDiv, int16_t& outClubRep, int& outRank, int& outTotalClubs, int& outAvgRep) {
    uint8_t dbInit = 0;
    if (!SafeRead(ADDR_G_DB_INITIALIZED, dbInit) || dbInit == 0) return false;

    uintptr_t dbPtr = 0;
    if (!SafeRead(ADDR_G_DATABASE, dbPtr) || !dbPtr) return false;

    uintptr_t clubTable = 0;
    int32_t clubCount = 0;
    if (!SafeRead(dbPtr + 0x10, clubTable) || !clubTable) return false;
    if (!SafeRead(dbPtr + 0x14, clubCount) || clubCount <= 0 || clubCount > 50000) return false;

    outClubRep = fpClubGetReputation(pTargetClub);
    std::vector<int16_t> divReps;
    divReps.reserve(32);

    int64_t repSum = 0;
    for (int32_t i = 0; i < clubCount; ++i) {
        void* pClub = nullptr;
        if (!SafeRead(clubTable + i * 4, pClub) || !pClub) continue;

        void* pDiv = GetClubDivision(pClub);
        if (pDiv == pTargetDiv) {
            int16_t rep = fpClubGetReputation(pClub);
            divReps.push_back(rep);
            repSum += rep;
        }
    }

    outTotalClubs = static_cast<int>(divReps.size());
    if (outTotalClubs < 6) return false;

    std::sort(divReps.begin(), divReps.end(), std::greater<int16_t>());
    outAvgRep = static_cast<int>(repSum / outTotalClubs);

    outRank = outTotalClubs - 1;
    for (int i = 0; i < outTotalClubs; ++i) {
        if (divReps[i] <= outClubRep) {
            outRank = i;
            break;
        }
    }
    return true;
}

void LogAdjustment(void* pClub, int16_t clubRep, int avgRep, int rank, int total, uint8_t oldExp, uint8_t newExp, uint8_t subFlag) {
    FILE* f = nullptr;
    if (fopen_s(&f, "fm07_board.log", "a") == 0 && f) {
        int16_t year = 0;
        SafeRead(ADDR_G_CURRENT_YEAR, year);
        fprintf(f, "[%d] Club=0x%p Rep=%d (DivAvg=%d, Rank=%d/%d) Expectation: %u -> %u (AvoidFlag=%u)\n",
                year, pClub, clubRep, avgRep, rank + 1, total, oldExp, newExp, subFlag);
        fclose(f);
    }
}

void __fastcall Hook_SetCompExpectation(void* pThis, void* /*edx*/, void* pComp, uint8_t expectation) {
    uint8_t finalExp = expectation;

    if (pThis) {
        void* pClub = nullptr;
        SafeRead(reinterpret_cast<uintptr_t>(pThis) + 0x08, pClub);

        if (pClub) {
            void* pCurrentDiv = GetClubDivision(pClub);

            if (pCurrentDiv != nullptr && (pComp == nullptr || pComp == pCurrentDiv)) {
                int16_t clubRep = 0;
                int rank = 0, totalClubs = 0, avgRep = 0;

                if (GetDivisionReputationStats(pClub, pCurrentDiv, clubRep, rank, totalClubs, avgRep)) {
                    double percentile = static_cast<double>(rank + 1) / static_cast<double>(totalClubs);
                    int repDeficit = avgRep - clubRep;

                    if (percentile >= 0.80 || repDeficit >= 900) {
                        if (finalExp == EXP_SAFE_MID_TABLE ||
                            finalExp == EXP_STAY_CLEAR_RELEG ||
                            finalExp == EXP_RESPECTABLE_POSITION) {
                            finalExp = EXP_RELEGATION_BATTLE;
                            uint8_t subFlag = (percentile >= 0.90 || repDeficit >= 1300) ? 0 : 1;
                            SafeWrite<uint8_t>(reinterpret_cast<uintptr_t>(pThis) + 0xF8, subFlag);
                            LogAdjustment(pClub, clubRep, avgRep, rank, totalClubs, expectation, finalExp, subFlag);
                        }
                    } else if (percentile >= 0.65 || repDeficit >= 500) {
                        if (finalExp == EXP_SAFE_MID_TABLE || finalExp == EXP_RESPECTABLE_POSITION) {
                            finalExp = EXP_STAY_CLEAR_RELEG;
                            LogAdjustment(pClub, clubRep, avgRep, rank, totalClubs, expectation, finalExp, 1);
                        }
                    }
                }
            }
        }
    }

    fpSetCompExpectation(pThis, pComp, finalExp);
}

} // namespace

void InitBoardHelperHooks() {
    if (MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_SET_COMP_EXPECTATION),
                      reinterpret_cast<LPVOID>(&Hook_SetCompExpectation),
                      reinterpret_cast<LPVOID*>(&fpSetCompExpectation)) == MH_OK) {
        MH_EnableHook(reinterpret_cast<LPVOID>(ADDR_SET_COMP_EXPECTATION));
    }
}
