#include "board_helper.h"
#include "MinHook.h"
#include <windows.h>
#include <cstdio>
#include <cstdint>
#include <cstdarg>

namespace {

// Verified FM 2007 addresses (base 0x00400000)
constexpr uintptr_t ADDR_CALC_SEASON_EXPECTATIONS = 0x00440000; // __thiscall uint8_t (void* pClubConfidence)
constexpr uintptr_t ADDR_TEAM_GET_OUTER_CLUB      = 0x00B46D10; // __thiscall void* (void* pTeam)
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
typedef void*(__thiscall* TeamGetOuterClub_t)(void* pTeam);

CalcSeasonExpectations_t fpCalcSeasonExpectations = nullptr;
TeamGetOuterClub_t       fpTeamGetOuterClub       = reinterpret_cast<TeamGetOuterClub_t>(ADDR_TEAM_GET_OUTER_CLUB);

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

void LogLine(const char* mode, const char* fmt, ...) {
    FILE* f = nullptr;
    if (fopen_s(&f, "fm07_board.log", mode) == 0 && f) {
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
    if (!teamAddr) return ok;

    uint8_t expEnum2C = 0; // 0..11 expectation enum (5=relegation battle, 6=stay clear, 7=safe mid-table)
    uint8_t predPos59 = 0; // 0..N-1 predicted league finish position
    SafeRead(confAddr + 0x2C, expEnum2C);
    SafeRead(confAddr + 0x59, predPos59);

    uintptr_t currentDiv = 0;
    uintptr_t lastDiv = 0;
    int16_t teamRep = 0;
    SafeRead(teamAddr + 0x54, currentDiv);
    SafeRead(teamAddr + 0x5C, lastDiv);
    SafeRead(teamAddr + 0x6C, teamRep);
    if (!currentDiv) return ok;

    // 1. Check promotion status
    bool isPromoted = false;
    if (lastDiv != 0 && lastDiv != currentDiv) {
        int16_t curDivRep = 0, lastDivRep = 0;
        SafeRead(currentDiv + 0x6C, curDivRep);
        SafeRead(lastDiv + 0x6C, lastDivRep);
        if (curDivRep > lastDivRep) {
            isPromoted = true;
        }
    }

    // 2. Read club bank balance (+0xF0) & remaining transfer budget (+0x3C) from CLUB->FINANCE (+0xFC)
    bool hasFinances = false;
    int32_t bankBalance = 0;
    int32_t transferBudget = 0;
    void* pOuterClub = fpTeamGetOuterClub(reinterpret_cast<void*>(teamAddr));
    if (pOuterClub) {
        uintptr_t financeAddr = 0;
        if (SafeRead(reinterpret_cast<uintptr_t>(pOuterClub) + 0xFC, financeAddr) && financeAddr) {
            if (SafeRead(financeAddr + 0xF0, bankBalance) &&
                SafeRead(financeAddr + 0x3C, transferBudget)) {
                hasFinances = true;
            }
        }
    }

    uint8_t newExpEnum = expEnum2C;
    const char* reason = nullptr;

    // Rule A: Newly promoted clubs -> cap unrealistic mid-table / stay-clear goals at Relegation Battle (5)
    if (isPromoted) {
        if (newExpEnum == EXP_SAFE_MID_TABLE ||
            newExpEnum == EXP_STAY_CLEAR_RELEG ||
            newExpEnum == EXP_RESPECTABLE_POSITION) {
            newExpEnum = EXP_RELEGATION_BATTLE;
            reason = "PROMOTED";
        }
    }
    // Rule B: Non-promoted bottom-of-table underdogs (media predicts 18th or lower, predPos59 >= 17)
    else if (predPos59 >= 17) {
        if (hasFinances && (bankBalance < 0 || transferBudget <= 0)) {
            if (newExpEnum == EXP_SAFE_MID_TABLE ||
                newExpEnum == EXP_STAY_CLEAR_RELEG ||
                newExpEnum == EXP_RESPECTABLE_POSITION) {
                newExpEnum = EXP_RELEGATION_BATTLE;
                reason = "UNDERDOG_BROKE";
            }
        } else if (newExpEnum == EXP_SAFE_MID_TABLE ||
                   newExpEnum == EXP_RESPECTABLE_POSITION) {
            newExpEnum = EXP_STAY_CLEAR_RELEG;
            reason = "UNDERDOG";
        }
    }
    // Rule C: Bottom-half clubs in debt (predPos59 >= 11 and negative bank balance)
    else if (predPos59 >= 11 && hasFinances && bankBalance < 0) {
        if (newExpEnum == EXP_SAFE_MID_TABLE ||
            newExpEnum == EXP_RESPECTABLE_POSITION) {
            newExpEnum = EXP_STAY_CLEAR_RELEG;
            reason = "DEBT_AUSTERITY";
        }
    }

    int16_t year = 0;
    SafeRead(ADDR_G_CURRENT_YEAR, year);

    if (newExpEnum != expEnum2C && reason != nullptr) {
        SafeWrite<uint8_t>(confAddr + 0x2C, newExpEnum);
        LogLine("a", "[%d] ADJUSTED (%s) Team=0x%p Rep=%d PredPos=%u Bal=%d TB=%d Enum: %u -> %u\n",
                year, reason, reinterpret_cast<void*>(teamAddr), teamRep, predPos59,
                bankBalance, transferBudget, expEnum2C, newExpEnum);
    } else if (isPromoted) {
        LogLine("a", "[%d] PROMOTED_OK Team=0x%p Rep=%d PredPos=%u Bal=%d TB=%d Enum=%u\n",
                year, reinterpret_cast<void*>(teamAddr), teamRep, predPos59,
                bankBalance, transferBudget, expEnum2C);
    }

    return ok;
}

} // namespace

void InitBoardHelperHooks() {
    LogLine("w", "=== BoardHelper initialized (hooking 0x00440000) ===\n");
    if (MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_CALC_SEASON_EXPECTATIONS),
                      reinterpret_cast<LPVOID>(&Hook_CalcSeasonExpectations),
                      reinterpret_cast<LPVOID*>(&fpCalcSeasonExpectations)) == MH_OK) {
        MH_EnableHook(reinterpret_cast<LPVOID>(ADDR_CALC_SEASON_EXPECTATIONS));
    }
}
