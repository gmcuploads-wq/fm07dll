#include "board_helper.h"
#include "MinHook.h"
#include <windows.h>
#include <cstdio>
#include <cstdint>
#include <vector>
#include <algorithm>

namespace {

constexpr uintptr_t ADDR_CALC_SEASON_EXPECTATIONS = 0x00440000; // __thiscall uint8_t (void* pClubConfidence)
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
CalcSeasonExpectations_t fpCalcSeasonExpectations = nullptr;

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

void* GetOuterClubDivision(uintptr_t outerClub) {
    uintptr_t vtable = 0;
    if (!SafeRead(outerClub, vtable) || !vtable) return nullptr;
    uintptr_t fnAddr = 0;
    if (!SafeRead(vtable + 0x60, fnAddr) || !fnAddr) return nullptr;
    typedef void* (__thiscall* GetDiv_t)(void*);
    return reinterpret_cast<GetDiv_t>(fnAddr)(reinterpret_cast<void*>(outerClub));
}

// Scan g_Database clubs -> First Team (+0x54 on outer CLUB) -> division (+0x54 on TEAM)
bool GetDivisionStatsFromTeams(int16_t targetTeamRep, uintptr_t targetDiv, int& outRank, int& outTotalClubs, int& outAvgRep) {
    uint8_t dbInit = 0;
    if (!SafeRead(ADDR_G_DB_INITIALIZED, dbInit) || dbInit == 0) return false;

    uintptr_t dbPtr = 0;
    if (!SafeRead(ADDR_G_DATABASE, dbPtr) || !dbPtr) return false;

    uintptr_t clubTable = 0;
    uintptr_t field14 = 0;
    if (!SafeRead(dbPtr + 0x10, clubTable) || !clubTable) return false;
    if (!SafeRead(dbPtr + 0x14, field14) || !field14) return false;

    int32_t clubCount = 0;
    if (field14 > clubTable && (field14 - clubTable) < 0x100000) {
        clubCount = static_cast<int32_t>((field14 - clubTable) / 4);
    } else {
        clubCount = static_cast<int32_t>(field14);
    }
    if (clubCount <= 0 || clubCount > 100000) return false;

    typedef int16_t(__thiscall* ClubGetRep_t)(void*);
    auto fnGetRep = reinterpret_cast<ClubGetRep_t>(0x00B55D50);

    std::vector<int16_t> divReps;
    divReps.reserve(32);
    int64_t repSum = 0;

    for (int32_t i = 0; i < clubCount; ++i) {
        uintptr_t outerClub = 0;
        if (!SafeRead(clubTable + i * 4, outerClub) || !outerClub) continue;

        uintptr_t outerDiv = reinterpret_cast<uintptr_t>(GetOuterClubDivision(outerClub));
        if (!outerDiv) continue;

        uintptr_t innerComp = 0;
        SafeRead(outerDiv + 0xA0, innerComp);

        if (outerDiv == targetDiv || innerComp == targetDiv) {
            int16_t rep = fnGetRep(reinterpret_cast<void*>(outerClub));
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

uint8_t __fastcall Hook_CalcSeasonExpectations(void* pClubConfidence, void* /*edx*/) {
    uint8_t ok = fpCalcSeasonExpectations(pClubConfidence);
    if (!ok || !pClubConfidence) return ok;

    uintptr_t confAddr = reinterpret_cast<uintptr_t>(pClubConfidence);
    uintptr_t teamAddr = 0;
    SafeRead(confAddr + 0x1C, teamAddr);
    if (!teamAddr) return ok;

    uint8_t expEnum2C = 0; // 0..11 expectation enum (5=relegation battle, 6=stay clear, 7=safe mid-table)
    uint8_t predPos4A = 0; // 0..N-1 predicted league finish
    uint8_t predPos59 = 0; // 0..N-1 predicted league finish
    SafeRead(confAddr + 0x2C, expEnum2C);
    SafeRead(confAddr + 0x4A, predPos4A);
    SafeRead(confAddr + 0x59, predPos59);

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
    bool hasStats = GetDivisionStatsFromTeams(teamRep, currentDiv, rank, totalClubs, avgRep);

    uint8_t newExpEnum = expEnum2C;
    uint8_t newPredPos = predPos59;

    if (hasStats) {
        double percentile = static_cast<double>(rank + 1) / static_cast<double>(totalClubs);
        int repDeficit = avgRep - teamRep;

        // Newly promoted teams in bottom 60% of division reputation, OR bottom 25% / -800 rep deficit
        if ((isPromoted && (percentile >= 0.40 || repDeficit >= 300)) ||
            percentile >= 0.75 || repDeficit >= 800) {
            if (newExpEnum == EXP_SAFE_MID_TABLE ||
                newExpEnum == EXP_STAY_CLEAR_RELEG ||
                newExpEnum == EXP_RESPECTABLE_POSITION) {
                newExpEnum = EXP_RELEGATION_BATTLE;
                uint8_t bottomPos = static_cast<uint8_t>(totalClubs - 1);
                if (newPredPos < bottomPos) newPredPos = bottomPos;
            }
        } else if (percentile >= 0.60 || repDeficit >= 450) {
            if (newExpEnum == EXP_SAFE_MID_TABLE || newExpEnum == EXP_RESPECTABLE_POSITION) {
                newExpEnum = EXP_STAY_CLEAR_RELEG;
                uint8_t lowerPos = static_cast<uint8_t>(totalClubs - 3);
                if (newPredPos < lowerPos) newPredPos = lowerPos;
            }
        }
    } else if (isPromoted) {
        // Fallback if division scan didn't match: still protect newly promoted teams from Safe Mid-Table
        if (newExpEnum == EXP_SAFE_MID_TABLE ||
            newExpEnum == EXP_STAY_CLEAR_RELEG ||
            newExpEnum == EXP_RESPECTABLE_POSITION) {
            newExpEnum = EXP_RELEGATION_BATTLE;
        }
    }

    int16_t year = 0;
    SafeRead(ADDR_G_CURRENT_YEAR, year);

    if (newExpEnum != expEnum2C || newPredPos != predPos59) {
        SafeWrite<uint8_t>(confAddr + 0x2C, newExpEnum);
        SafeWrite<uint8_t>(confAddr + 0x4A, newPredPos);
        SafeWrite<uint8_t>(confAddr + 0x59, newPredPos);
        LogLine("[%d] ADJUSTED Team=0x%p Promoted=%d Rep=%d (DivAvg=%d, Rank=%d/%d) Enum: %u->%u | PredPos: %u->%u\n",
                year, reinterpret_cast<void*>(teamAddr), isPromoted ? 1 : 0, teamRep, avgRep,
                hasStats ? (rank + 1) : 0, totalClubs, expEnum2C, newExpEnum, predPos59, newPredPos);
    } else if (isPromoted) {
        LogLine("[%d] PROMOTED_OK Team=0x%p Rep=%d (DivAvg=%d, Rank=%d/%d) Enum=%u PredPos=%u\n",
                year, reinterpret_cast<void*>(teamAddr), teamRep, avgRep,
                hasStats ? (rank + 1) : 0, totalClubs, expEnum2C, predPos59);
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
