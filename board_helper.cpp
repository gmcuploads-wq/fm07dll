#include "board_helper.h"
#include "MinHook.h"
#include <windows.h>
#include <cstdio>
#include <cstdint>
#include <vector>
#include <algorithm>

namespace {

// Verified FM 2007 addresses (base 0x00400000)
constexpr uintptr_t ADDR_CALC_SEASON_EXPECTATIONS = 0x00440000; // __thiscall uint8_t (void* pClubConfidence)
constexpr uintptr_t ADDR_CLUB_GET_REPUTATION      = 0x00B55D50; // __thiscall int16_t (void* pOuterClub)
constexpr uintptr_t ADDR_G_DATABASE               = 0x0183FE98;
constexpr uintptr_t ADDR_G_DB_INITIALIZED         = 0x0183FFEC;
constexpr uintptr_t ADDR_G_CURRENT_YEAR           = 0x0183FFDA;

enum LeagueExpectation : uint8_t {
    EXP_WIN_TITLE            = 0,
    EXP_CHALLENGE_TITLE      = 1,
    EXP_TOP_FINISH           = 2,
    EXP_WIN_PROMOTION        = 3,
    EXP_RESPECTABLE_POSITION = 4,
    EXP_RELEGATION_BATTLE    = 5,
    EXP_STAY_CLEAR_RELEG     = 6,
    EXP_SAFE_MID_TABLE       = 7,
    EXP_PLAYOFFS             = 8,
    EXP_CONTINENTAL_1        = 10,
    EXP_CONTINENTAL_2        = 11
};

typedef uint8_t(__thiscall* CalcSeasonExpectations_t)(void* pClubConfidence);
typedef int16_t(__thiscall* ClubGetReputation_t)(void* pOuterClub);

CalcSeasonExpectations_t fpCalcSeasonExpectations = nullptr;
ClubGetReputation_t      fpClubGetReputation      = reinterpret_cast<ClubGetReputation_t>(ADDR_CLUB_GET_REPUTATION);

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

void* GetOuterClubDivision(void* pOuterClub) {
    uintptr_t clubAddr = reinterpret_cast<uintptr_t>(pOuterClub);
    uintptr_t vtable = 0;
    if (!SafeRead(clubAddr, vtable) || !vtable) return nullptr;

    uintptr_t fnAddr = 0;
    if (!SafeRead(vtable + 0x60, fnAddr) || !fnAddr) return nullptr;

    typedef void* (__thiscall* GetDiv_t)(void*);
    return reinterpret_cast<GetDiv_t>(fnAddr)(pOuterClub);
}

bool GetDivisionReputationStats(int16_t targetTeamRep, void* pTargetDiv, int& outRank, int& outTotalClubs, int& outAvgRep) {
    uint8_t dbInit = 0;
    if (!SafeRead(ADDR_G_DB_INITIALIZED, dbInit) || dbInit == 0) return false;

    uintptr_t dbPtr = 0;
    if (!SafeRead(ADDR_G_DATABASE, dbPtr) || !dbPtr) return false;

    uintptr_t clubTable = 0;
    int32_t clubCount = 0;
    if (!SafeRead(dbPtr + 0x10, clubTable) || !clubTable) return false;
    if (!SafeRead(dbPtr + 0x14, clubCount) || clubCount <= 0 || clubCount > 50000) return false;

    std::vector<int16_t> divReps;
    divReps.reserve(32);

    int64_t repSum = 0;
    for (int32_t i = 0; i < clubCount; ++i) {
        void* pOuterClub = nullptr;
        if (!SafeRead(clubTable + i * 4, pOuterClub) || !pOuterClub) continue;

        void* pDiv = GetOuterClubDivision(pOuterClub);
        uintptr_t innerComp = 0;
        if (pDiv) {
            SafeRead(reinterpret_cast<uintptr_t>(pDiv) + 0xA0, innerComp);
        }
        if (pDiv == pTargetDiv || reinterpret_cast<void*>(innerComp) == pTargetDiv) {
            int16_t rep = fpClubGetReputation(pOuterClub);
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
        if (divReps[i] <= targetTeamRep) {
            outRank = i;
            break;
        }
    }
    return true;
}

void LogLine(const char* fmt, ...) {
    FILE* f = nullptr;
    if (fopen_s(&f, "fm07_board.log", "a") == 0 && f) {
        va_list args;
        va_start(args, fmt);
        vfprintf(f, fmt, args);
        va_end(args);
        fflush(f);
        fclose(f);
    }
}

uint8_t __fastcall Hook_CalcSeasonExpectations(void* pClubConfidence, void* /*edx*/) {
    uint8_t ok = fpCalcSeasonExpectations(pClubConfidence);
    if (!ok || !pClubConfidence) return ok;

    uintptr_t confAddr = reinterpret_cast<uintptr_t>(pClubConfidence);
    uintptr_t teamAddr = 0;
    SafeRead(confAddr + 0x1C, teamAddr);

    uint8_t exp4A = 0, exp59 = 0;
    SafeRead(confAddr + 0x4A, exp4A);
    SafeRead(confAddr + 0x59, exp59);

    if (!teamAddr) {
        LogLine("[0x00440000] pConf=0x%p teamAddr=0 exp4A=%u exp59=%u\n", pClubConfidence, exp4A, exp59);
        return ok;
    }

    uintptr_t currentDiv = 0;
    uintptr_t lastDiv = 0;
    int16_t teamRep = 0;
    SafeRead(teamAddr + 0x54, currentDiv);
    SafeRead(teamAddr + 0x5C, lastDiv);
    SafeRead(teamAddr + 0x6C, teamRep);

    if (!currentDiv) return ok;

    bool isPromoted = false;
    if (lastDiv != 0 && lastDiv != currentDiv) {
        int16_t curDivRep = 0, lastDivRep = 0;
        SafeRead(currentDiv + 0x6C, curDivRep);
        SafeRead(lastDiv + 0x6C, lastDivRep);
        if (curDivRep > lastDivRep) {
            isPromoted = true;
        }
    }

    int rank = 0, totalClubs = 0, avgRep = 0;
    if (!GetDivisionReputationStats(teamRep, reinterpret_cast<void*>(currentDiv), rank, totalClubs, avgRep)) {
        LogLine("[0x00440000] Team=0x%p Rep=%d Promoted=%d exp4A=%u exp59=%u (div stats unavailable)\n",
                reinterpret_cast<void*>(teamAddr), teamRep, isPromoted ? 1 : 0, exp4A, exp59);
        return ok;
    }

    uint8_t origExp = exp59;
    uint8_t newExp = origExp;
    double percentile = static_cast<double>(rank + 1) / static_cast<double>(totalClubs);
    int repDeficit = avgRep - teamRep;

    if ((isPromoted && (percentile >= 0.50 || repDeficit >= 400)) ||
        percentile >= 0.80 || repDeficit >= 900) {
        if (newExp == EXP_SAFE_MID_TABLE ||
            newExp == EXP_STAY_CLEAR_RELEG ||
            newExp == EXP_RESPECTABLE_POSITION) {
            newExp = EXP_RELEGATION_BATTLE;
        }
    } else if (percentile >= 0.65 || repDeficit >= 500) {
        if (newExp == EXP_SAFE_MID_TABLE || newExp == EXP_RESPECTABLE_POSITION) {
            newExp = EXP_STAY_CLEAR_RELEG;
        }
    }

    int16_t year = 0;
    SafeRead(ADDR_G_CURRENT_YEAR, year);

    if (newExp != origExp) {
        SafeWrite<uint8_t>(confAddr + 0x4A, newExp);
        SafeWrite<uint8_t>(confAddr + 0x59, newExp);
        LogLine("[%d] ADJUSTED Team=0x%p Promoted=%d Rep=%d (DivAvg=%d, Rank=%d/%d) Expectation: %u -> %u\n",
                year, reinterpret_cast<void*>(teamAddr), isPromoted ? 1 : 0, teamRep, avgRep, rank + 1, totalClubs, origExp, newExp);
    } else {
        LogLine("[%d] KEPT Team=0x%p Promoted=%d Rep=%d (DivAvg=%d, Rank=%d/%d) Expectation: %u\n",
                year, reinterpret_cast<void*>(teamAddr), isPromoted ? 1 : 0, teamRep, avgRep, rank + 1, totalClubs, origExp);
    }

    return ok;
}

} // namespace

void InitBoardHelperHooks() {
    LogLine("=== BoardHelper initialized (hooking 0x00440000) ===\n");
    if (MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_CALC_SEASON_EXPECTATIONS),
                      reinterpret_cast<LPVOID>(&Hook_CalcSeasonExpectations),
                      reinterpret_cast<LPVOID*>(&fpCalcSeasonExpectations)) == MH_OK) {
        MH_EnableHook(reinterpret_cast<LPVOID>(ADDR_CALC_SEASON_EXPECTATIONS));
    }
}
