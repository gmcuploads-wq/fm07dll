#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "board_helper.h"
#include "config.h"
#include "MinHook.h"
#include <windows.h>
#include <cstdio>
#include <cstdint>
#include <cstdarg>
#include <string>

namespace {

// Verified FM 2007 addresses (base 0x00400000)
constexpr uintptr_t ADDR_CALC_SEASON_EXPECTATIONS = 0x00440000; // __thiscall uint8_t (void* pClubConfidence)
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

using CalcSeasonExpectations_t = uint8_t(__thiscall*)(void* pClubConfidence);
CalcSeasonExpectations_t fpCalcSeasonExpectations = nullptr;

bool IsReadableMemory(uintptr_t addr, size_t size) {
    if (addr < 0x00010000 || addr > 0x7FFEFFFF || size == 0 || addr > UINTPTR_MAX - size) {
        return false;
    }

    uintptr_t cur = addr;
    uintptr_t end = addr + size;
    while (cur < end) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(cur), &mbi, sizeof(mbi)) == 0) return false;
        if (mbi.State != MEM_COMMIT) return false;
        DWORD prot = mbi.Protect & 0xFF;
        bool readable = (prot == PAGE_READONLY || prot == PAGE_READWRITE ||
                         prot == PAGE_WRITECOPY || prot == PAGE_EXECUTE_READ ||
                         prot == PAGE_EXECUTE_READWRITE || prot == PAGE_EXECUTE_WRITECOPY);
        if (!readable) return false;
        uintptr_t regionEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (regionEnd <= cur) return false;
        cur = regionEnd;
    }
    return true;
}

bool IsWritableMemory(uintptr_t addr, size_t size) {
    if (addr < 0x00010000 || addr > 0x7FFEFFFF || size == 0 || addr > UINTPTR_MAX - size) {
        return false;
    }

    uintptr_t cur = addr;
    uintptr_t end = addr + size;
    while (cur < end) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(cur), &mbi, sizeof(mbi)) == 0) return false;
        if (mbi.State != MEM_COMMIT) return false;
        DWORD prot = mbi.Protect & 0xFF;
        bool writable = (prot == PAGE_READWRITE || prot == PAGE_WRITECOPY ||
                         prot == PAGE_EXECUTE_READWRITE || prot == PAGE_EXECUTE_WRITECOPY);
        if (!writable) return false;
        uintptr_t regionEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (regionEnd <= cur) return false;
        cur = regionEnd;
    }
    return true;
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

std::string GetBoardLogPath() {
    char exePath[MAX_PATH] = { 0 };
    GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    std::string dir(exePath);
    size_t pos = dir.find_last_of("\\/");
    if (pos != std::string::npos) {
        dir = dir.substr(0, pos + 1);
    }
    return dir + "fm07_board.log";
}

void LogLine(const char* mode, const char* fmt, ...) {
    if (!g_Config.DebugLogging) return;

    static std::string logPath = GetBoardLogPath();
    FILE* f = nullptr;
    if (fopen_s(&f, logPath.c_str(), mode) == 0 && f) {
        va_list args;
        va_start(args, fmt);
        vfprintf(f, fmt, args);
        va_end(args);
        fflush(f);
        fclose(f);
    }
}

// Resolves COMP reputation & division_level whether divAddr is a playable outer division (+0xA0)
// or a base COMP object (+0x00).
bool ResolveDivisionInfo(uintptr_t divAddr, int16_t& outRep, int8_t& outLevel) {
    if (!divAddr) return false;

    // 1. Playable division: COMP is embedded at +0xA0 (rep at +0x10C, level at +0xE4)
    int16_t repA0 = 0;
    if (SafeRead(divAddr + 0xA0 + 0x6C, repA0) && repA0 >= 1 && repA0 <= 10000) {
        int8_t lvlA0 = 0;
        // Verified REAL_COMP::division_level offset: outerDiv + 0xE4
        if (SafeRead(divAddr + 0xE4, lvlA0) && lvlA0 >= 1 && lvlA0 <= 20) {
            outRep   = repA0;
            outLevel = lvlA0;
            return true;
        }
        // Fallback: check embedded COMP + 0x70
        if (SafeRead(divAddr + 0xA0 + 0x70, lvlA0) && lvlA0 >= 1 && lvlA0 <= 20) {
            outRep   = repA0;
            outLevel = lvlA0;
            return true;
        }
        outRep   = repA0;
        outLevel = 0;
        return true;
    }

    // 2. Fallback: base COMP object (rep at +0x6C, level at +0x70)
    int16_t repDirect = 0;
    int8_t  lvlDirect = 0;
    if (SafeRead(divAddr + 0x6C, repDirect) && repDirect >= 1 && repDirect <= 10000) {
        if (SafeRead(divAddr + 0x70, lvlDirect) && lvlDirect >= 1 && lvlDirect <= 20) {
            outLevel = lvlDirect;
        } else {
            outLevel = 0;
        }
        outRep = repDirect;
        return true;
    }

    return false;
}

uint8_t __fastcall Hook_CalcSeasonExpectations(void* pClubConfidence, void* /*edx*/) {
    uint8_t ok = fpCalcSeasonExpectations(pClubConfidence);
    if (!ok || !pClubConfidence || !g_Config.PromotedBoardFix) return ok;

    uintptr_t confAddr = reinterpret_cast<uintptr_t>(pClubConfidence);
    uintptr_t teamAddr = 0;
    SafeRead(confAddr + 0x1C, teamAddr);
    if (!teamAddr) return ok;

    uint8_t expEnum2C = 0; // 0..11 expectation enum (5=relegation battle, 6=stay clear, 7=safe mid-table)
    uint8_t predPos59 = 0; // 0..N-1 predicted league finish position
    SafeRead(confAddr + 0x2C, expEnum2C);
    SafeRead(confAddr + 0x59, predPos59);

    uintptr_t currentDiv = 0;
    uintptr_t lastDiv    = 0;
    int16_t   teamRep    = 0;
    SafeRead(teamAddr + 0x54, currentDiv);
    SafeRead(teamAddr + 0x5C, lastDiv);
    SafeRead(teamAddr + 0x6C, teamRep);
    if (!currentDiv) return ok;

    // Check promotion status using resolved COMP reputation and division tier level
    bool isPromoted = false;
    int16_t curDivRep = 0, lastDivRep = 0;
    int8_t  curDivLvl = 0, lastDivLvl = 0;
    if (lastDiv != 0 && lastDiv != currentDiv &&
        ResolveDivisionInfo(currentDiv, curDivRep, curDivLvl) &&
        ResolveDivisionInfo(lastDiv, lastDivRep, lastDivLvl)) {
        if (curDivRep > lastDivRep || (curDivLvl > 0 && lastDivLvl > 0 && curDivLvl < lastDivLvl)) {
            isPromoted = true;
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
    // Rule B: Non-promoted relegation-zone favorites (predicted 20th or lower, predPos59 >= 19)
    else if (predPos59 >= 19) {
        if (newExpEnum == EXP_SAFE_MID_TABLE ||
            newExpEnum == EXP_STAY_CLEAR_RELEG ||
            newExpEnum == EXP_RESPECTABLE_POSITION) {
            newExpEnum = EXP_RELEGATION_BATTLE;
            reason = "UNDERDOG_BOTTOM";
        }
    }
    // Rule C: Non-promoted lower-table underdogs (predicted 18th-19th, predPos59 >= 17)
    else if (predPos59 >= 17) {
        if (newExpEnum == EXP_SAFE_MID_TABLE ||
            newExpEnum == EXP_RESPECTABLE_POSITION) {
            newExpEnum = EXP_STAY_CLEAR_RELEG;
            reason = "UNDERDOG";
        }
    }

    int16_t year = 0;
    SafeRead(ADDR_G_CURRENT_YEAR, year);

    if (newExpEnum != expEnum2C && reason != nullptr) {
        SafeWrite<uint8_t>(confAddr + 0x2C, newExpEnum);
        LogLine("a", "[%d] ADJUSTED (%s) Team=0x%p Rep=%d PredPos=%u Enum: %u -> %u\n",
                year, reason, reinterpret_cast<void*>(teamAddr), teamRep, predPos59,
                expEnum2C, newExpEnum);
    } else if (isPromoted) {
        LogLine("a", "[%d] PROMOTED_OK Team=0x%p Rep=%d PredPos=%u Enum=%u\n",
                year, reinterpret_cast<void*>(teamAddr), teamRep, predPos59, expEnum2C);
    }

    return ok;
}

} // namespace

void InitBoardHelperHooks() {
    if (!g_Config.PromotedBoardFix) return;

    LogLine("w", "=== BoardHelper initialized (hooking 0x00440000) ===\n");
    MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_CALC_SEASON_EXPECTATIONS),
                  reinterpret_cast<LPVOID>(&Hook_CalcSeasonExpectations),
                  reinterpret_cast<LPVOID*>(&fpCalcSeasonExpectations));
}
