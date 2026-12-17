#include "board_helper.h"
#include "MinHook.h"
#include <windows.h>
#include <cstdio>
#include <cstdint>
#include <vector>
#include <algorithm>

namespace {

constexpr uintptr_t ADDR_SET_COMP_EXPECTATION = 0x00600980; // __thiscall (void* this, void* comp, uint8_t enumVal)
constexpr uintptr_t ADDR_CLUB_GET_REPUTATION  = 0x00B55D50; // __thiscall int16_t (void* outerClub)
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
typedef int16_t(__thiscall* ClubGetReputation_t)(void* pOuterClub);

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

// Outer CLUB* has First Team TEAM* at +0x54 (or via GetClubDivision vtable[0x60/4])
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

void LogAdjustment(void* pTeam, bool promoted, int16_t teamRep, int avgRep, int rank, int total, uint8_t oldExp, uint8_t newExp, uint8_t subFlag) {
    FILE* f = nullptr;
    if (fopen_s(&f, "fm07_board.log", "a") == 0 && f) {
        int16_t year = 0;
        SafeRead(ADDR_G_CURRENT_YEAR, year);
        fprintf(f, "[%d] Team=0x%p Promoted=%d Rep=%d (DivAvg=%d, Rank=%d/%d) Expectation: %u -> %u (AvoidFlag=%u)\n",
                year, pTeam, promoted ? 1 : 0, teamRep, avgRep, rank + 1, total, oldExp, newExp, subFlag);
        fflush(f);
        fclose(f);
    }
}


void __fastcall Hook_SetCompExpectation(void* pThis, void* /*edx*/, void* pComp, uint8_t expectation) {
    // 1. Let vanilla run first so FUN_0043bd60 populates pThis + 0x08 (TEAM*) and pThis + 0x04 (COMP*)
    fpSetCompExpectation(pThis, pComp, expectation);

    if (!pThis) return;

    uintptr_t thisAddr = reinterpret_cast<uintptr_t>(pThis);
    uintptr_t teamAddr = 0;
    SafeRead(thisAddr + 0x08, teamAddr);

    // Fallback: if +0x08 isn't TEAM*, check +0x04 or log the struct pointers so we see exact layout
    if (!teamAddr) {
        FILE* f = nullptr;
        if (fopen_s(&f, "fm07_board.log", "a") == 0 && f) {
            uintptr_t ptr0 = 0, ptr4 = 0;
            SafeRead(thisAddr + 0x00, ptr0);
            SafeRead(thisAddr + 0x04, ptr4);
            fprintf(f, "[DEBUG] pThis=0x%p (+0=0x%p, +4=0x%p, +8=0x%p) pComp=0x%p rawExp=%u\n",
                    pThis, reinterpret_cast<void*>(ptr0), reinterpret_cast<void*>(ptr4),
                    reinterpret_cast<void*>(teamAddr), pComp, expectation);
            fflush(f);
            fclose(f);
        }
        return;
    }

    uintptr_t currentDiv = 0;
    uintptr_t lastDiv = 0;
    int16_t teamRep = 0;

    SafeRead(teamAddr + 0x54, currentDiv);
    SafeRead(teamAddr + 0x5C, lastDiv);
    SafeRead(teamAddr + 0x6C, teamRep);

    if (currentDiv == 0) return;

    // Only adjust domestic league expectations (where pComp matches currentDiv)
    if (pComp != nullptr && reinterpret_cast<uintptr_t>(pComp) != currentDiv) return;

    bool isPromoted = false;
    if (lastDiv != 0 && lastDiv != currentDiv) {
        int16_t curDivRep = 0, lastDivRep = 0;
        SafeRead(currentDiv + 0x6C, curDivRep);
        SafeRead(lastDiv + 0x6C, lastDivRep);
        if (curDivRep > lastDivRep) {
            isPromoted = true;
        }
    }

    // Match inner COMP* (outerDiv + 0xA0) or outer REAL_COMP* when scanning g_Database clubs
    int rank = 0, totalClubs = 0, avgRep = 0;
    if (!GetDivisionReputationStats(teamRep, reinterpret_cast<void*>(currentDiv), rank, totalClubs, avgRep)) {
        return;
    }

    uint8_t finalExp = expectation;
    double percentile = static_cast<double>(rank + 1) / static_cast<double>(totalClubs);
    int repDeficit = avgRep - teamRep;

    if ((isPromoted && (percentile >= 0.50 || repDeficit >= 400)) ||
        percentile >= 0.80 || repDeficit >= 900) {
        if (finalExp == EXP_SAFE_MID_TABLE ||
            finalExp == EXP_STAY_CLEAR_RELEG ||
            finalExp == EXP_RESPECTABLE_POSITION) {
            finalExp = EXP_RELEGATION_BATTLE;
            uint8_t subFlag = (isPromoted || percentile >= 0.90 || repDeficit >= 1300) ? 0 : 1;
            SafeWrite<uint8_t>(thisAddr + 0x134, finalExp);
            SafeWrite<uint8_t>(thisAddr + 0xF8, subFlag);
            LogAdjustment(reinterpret_cast<void*>(teamAddr), isPromoted, teamRep, avgRep, rank, totalClubs, expectation, finalExp, subFlag);
        }
    } else if (percentile >= 0.65 || repDeficit >= 500) {
        if (finalExp == EXP_SAFE_MID_TABLE || finalExp == EXP_RESPECTABLE_POSITION) {
            finalExp = EXP_STAY_CLEAR_RELEG;
            SafeWrite<uint8_t>(thisAddr + 0x134, finalExp);
            LogAdjustment(reinterpret_cast<void*>(teamAddr), isPromoted, teamRep, avgRep, rank, totalClubs, expectation, finalExp, 1);
        }
    }
}

} // namespace

void InitBoardHelperHooks() {
    if (MH_CreateHook(reinterpret_cast<LPVOID>(ADDR_SET_COMP_EXPECTATION),
                      reinterpret_cast<LPVOID>(&Hook_SetCompExpectation),
                      reinterpret_cast<LPVOID*>(&fpSetCompExpectation)) == MH_OK) {
        MH_EnableHook(reinterpret_cast<LPVOID>(ADDR_SET_COMP_EXPECTATION));
    }
}
