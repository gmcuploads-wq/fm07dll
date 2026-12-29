#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <cstdio>
#include <cstdlib>
#include <csignal>
#include <exception>
#include <string>
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <algorithm>
#include <functional>
#include <cmath>
#include "MinHook.h"
#include "save_helper.h"
#include "media_helper.h"
#include "match_helper.h"
#include "board_helper.h"
#include "training_helper.h"
#include "startup_profiler.h"
#include "match_ai.h"
#include "ui_helper.h"
#include "league_helper.h"
#include "contract_helper.h"
#include "manager_reputation.h"
#include "config.h"

// ============================================================================
// DirectSound Proxy Export Forwarding (System32\dsound.dll)
// ============================================================================
#pragma comment(linker, "/export:DirectSoundCreate=C:\\Windows\\System32\\dsound.DirectSoundCreate")
#pragma comment(linker, "/export:DirectSoundEnumerateA=C:\\Windows\\System32\\dsound.DirectSoundEnumerateA")
#pragma comment(linker, "/export:DirectSoundEnumerateW=C:\\Windows\\System32\\dsound.DirectSoundEnumerateW")
#pragma comment(linker, "/export:DirectSoundCaptureCreate=C:\\Windows\\System32\\dsound.DirectSoundCaptureCreate")
#pragma comment(linker, "/export:DirectSoundCaptureEnumerateA=C:\\Windows\\System32\\dsound.DirectSoundCaptureEnumerateA")
#pragma comment(linker, "/export:DirectSoundCaptureEnumerateW=C:\\Windows\\System32\\dsound.DirectSoundCaptureEnumerateW")
#pragma comment(linker, "/export:DirectSoundCreate8=C:\\Windows\\System32\\dsound.DirectSoundCreate8")
#pragma comment(linker, "/export:DirectSoundCaptureCreate8=C:\\Windows\\System32\\dsound.DirectSoundCaptureCreate8")
#pragma comment(linker, "/export:DirectSoundFullDuplexCreate=C:\\Windows\\System32\\dsound.DirectSoundFullDuplexCreate")
#pragma comment(linker, "/export:GetDeviceID=C:\\Windows\\System32\\dsound.GetDeviceID")

// ============================================================================
// FM 2007 Address Table (Base address 0x00400000)
// ============================================================================
constexpr uintptr_t ADDR_G_DATABASE      = 0x0183FE98; // DAT_0183fe98
constexpr uintptr_t ADDR_DAY_OF_YEAR     = 0x0183FFD8; // short (0..364)
constexpr uintptr_t ADDR_CURRENT_YEAR    = 0x0183FFDA; // short (e.g. 2007)
constexpr uintptr_t ADDR_DB_INITIALIZED  = 0x0183FFEC; // uint8_t (1 when DB is loaded)
constexpr uintptr_t ADDR_FINANCE_TICK    = 0x0076B520; // FINANCE_MANAGER::receive_message
constexpr uintptr_t ADDR_CLUB_GET_REP    = 0x00B55D50; // CLUB::get_reputation
constexpr uintptr_t ADDR_ADD_TV_REVENUE  = 0x00B9B2A0; // CLUB_FINANCE::add_tv_revenue
constexpr uintptr_t ADDR_ADD_PRIZE_MONEY = 0x00B9B2C0; // CLUB_FINANCE::add_prize_money
constexpr uintptr_t ADDR_ADD_SPONSORSHIP = 0x00B9B2F0; // CLUB_FINANCE::add_sponsorship

// ============================================================================
// Sports Interactive Internal Structs (Verified from Ghidra)
// ============================================================================
#pragma pack(push, 1)
struct SI_String {
    void*          vtable;    // +0x00
    const wchar_t* data;      // +0x04
    int32_t        length;    // +0x08
    int32_t        capacity;  // +0x0C
}; // 0x10 bytes

struct NATION {
    uint8_t   pad_00[0x18];
    int32_t   uid;            // +0x18
    int16_t   reputation;     // +0x1C (1..10000)
    int16_t   youth_rating;   // +0x1E (1..200)
    uint8_t   pad_20[0x0C];
    SI_String name;           // +0x2C
    SI_String short_name;     // +0x3C
};

struct COMP {
    uint8_t   pad_00[0x10];
    int32_t   uid;            // +0x10 (+0xB0 on outerDiv)
    uint8_t   pad_14[0x08];
    SI_String name;           // +0x1C (+0xBC on outerDiv)
    SI_String short_name;     // +0x2C (+0xCC on outerDiv)
    uint8_t   pad_3c[0x18];
    NATION*   nation;         // +0x54 (+0xF4 on outerDiv)
    COMP*     parent_comp;    // +0x58 (+0xF8 on outerDiv)
    uint8_t   pad_5c[0x10];
    int16_t   reputation;     // +0x6C (+0x10C on outerDiv)
    int8_t    comp_type;      // +0x6F
    int8_t    division_level; // +0x70
    uint8_t   pad_71[0x0B];
}; // 0x7C bytes

struct CLUB {
    uint8_t  pad_00[0x18];
    int32_t  uid;             // +0x18
    uint8_t  pad_1c[0xC0];
    COMP*    division;        // +0xDC
    uint8_t  pad_e0[0x0C];
    int16_t  reputation;      // +0xEC (1..10000)
    uint8_t  pad_ee[0xA2];
    void*    uefa_coeff_list; // +0x190 (UEFA 5-year coefficient array)
    uint8_t  pad_194[0x04];
    uint8_t  uefa_coeff_cnt;  // +0x198 (0..5 seasons)
};
#pragma pack(pop)

// ============================================================================
// Global State & Trampolines
// ============================================================================
using FinanceTick_t = void(__fastcall*)(void* thisPtr, void* edx, void* msgArg);
using AddIncome_t   = void(__fastcall*)(void* thisFinance, void* edx, int32_t amount);

static FinanceTick_t Original_FinanceTick   = nullptr;
static AddIncome_t   Original_AddTVRevenue  = nullptr;
static AddIncome_t   Original_AddPrizeMoney = nullptr;
static AddIncome_t   Original_AddSponsor    = nullptr;

static volatile const char* g_LastHookStage        = "None";
static int16_t              g_LastProcessedYear    = -1;
static void**               g_TrackedClubArray     = nullptr;
static int                  g_TrackedClubCount     = 0;
static DWORD                g_StartupTick          = GetTickCount();
static HMODULE              g_SelfModule           = nullptr;
static PVOID                g_VehHandle            = nullptr;
static char                 g_CrashLogPath[MAX_PATH] = { 0 };

static std::unordered_map<COMP*, int>     g_BaselineCompRep;
static std::unordered_map<void*, int16_t> g_PrevClubRep;
static std::unordered_map<uint8_t*, int>  g_BaselineNationRep;

// ============================================================================
// Crash & CRT Abort Logging Helpers
// ============================================================================
static void WriteCrashText(const char* msg) {
    const char* path = (g_CrashLogPath[0] != '\0') ? g_CrashLogPath : "fm07_crash.log";
    HANDLE hFile = CreateFileA(path, FILE_APPEND_DATA, FILE_SHARE_READ, nullptr,
                               OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
    if (hFile != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(hFile, msg, static_cast<DWORD>(strlen(msg)), &written, nullptr);
        FlushFileBuffers(hFile);
        CloseHandle(hFile);
    }
}

static void OnAbortSignal(int) {
    char buf[256];
    _snprintf_s(buf, sizeof(buf), _TRUNCATE,
                "=== FATAL: SIGABRT / CRT abort() | Last Hook Stage: %s ===\r\n",
                g_LastHookStage ? g_LastHookStage : "Unknown");
    WriteCrashText(buf);
}

static void OnTerminate() {
    char buf[256];
    _snprintf_s(buf, sizeof(buf), _TRUNCATE,
                "=== FATAL: std::terminate() | Last Hook Stage: %s ===\r\n",
                g_LastHookStage ? g_LastHookStage : "Unknown");
    WriteCrashText(buf);
    std::abort();
}

static void OnInvalidParam(const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, uintptr_t) {
    char buf[256];
    _snprintf_s(buf, sizeof(buf), _TRUNCATE,
                "=== FATAL: CRT invalid parameter | Last Hook Stage: %s ===\r\n",
                g_LastHookStage ? g_LastHookStage : "Unknown");
    WriteCrashText(buf);
}

static LONG CALLBACK Fm07VectoredCrashHandler(EXCEPTION_POINTERS* ep) {
    if (!ep || !ep->ExceptionRecord || !ep->ContextRecord) {
        return EXCEPTION_CONTINUE_SEARCH;
    }

    DWORD code = ep->ExceptionRecord->ExceptionCode;

    if (code == 0x406D1388 ||
        code == 0x40010006 ||
        code == 0xE06D7363 ||
        code == EXCEPTION_BREAKPOINT ||
        code == EXCEPTION_SINGLE_STEP) {
        return EXCEPTION_CONTINUE_SEARCH;
    }

    static volatile LONG inHandler = 0;
    if (InterlockedCompareExchange(&inHandler, 1, 0) != 0) {
        return EXCEPTION_CONTINUE_SEARCH;
    }

    const char* path = (g_CrashLogPath[0] != '\0') ? g_CrashLogPath : "fm07_crash.log";
    HANDLE hFile = CreateFileA(path, FILE_APPEND_DATA, FILE_SHARE_READ, nullptr,
                               OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
    if (hFile != INVALID_HANDLE_VALUE) {
        char buf[1024];
        uintptr_t eip     = static_cast<uintptr_t>(ep->ContextRecord->Eip);
        uintptr_t dllBase = reinterpret_cast<uintptr_t>(g_SelfModule);

        int len = _snprintf_s(buf, sizeof(buf), _TRUNCATE,
            "=== CRASH ===\r\n"
            "Exception Code : 0x%08lX\r\n"
            "Crash EIP      : 0x%08lX (DLL RVA: 0x%08lX)\r\n"
            "dsound.dll Base: 0x%08lX\r\n"
            "Registers      : EAX=0x%08lX EBX=0x%08lX ECX=0x%08lX EDX=0x%08lX\r\n"
            "Index/Stack    : ESI=0x%08lX EDI=0x%08lX ESP=0x%08lX EBP=0x%08lX\r\n"
            "Last Hook Stage: %s\r\n",
            code,
            static_cast<unsigned long>(eip),
            (eip >= dllBase) ? static_cast<unsigned long>(eip - dllBase) : 0UL,
            static_cast<unsigned long>(dllBase),
            ep->ContextRecord->Eax, ep->ContextRecord->Ebx,
            ep->ContextRecord->Ecx, ep->ContextRecord->Edx,
            ep->ContextRecord->Esi, ep->ContextRecord->Edi,
            ep->ContextRecord->Esp, ep->ContextRecord->Ebp,
            g_LastHookStage ? g_LastHookStage : "Unknown"
        );
        if (len > 0) {
            DWORD written = 0;
            WriteFile(hFile, buf, static_cast<DWORD>(len), &written, nullptr);
        }

        if (code == EXCEPTION_ACCESS_VIOLATION && ep->ExceptionRecord->NumberParameters >= 2) {
            len = _snprintf_s(buf, sizeof(buf), _TRUNCATE, "Access Type    : %s at 0x%08lX\r\n",
                ep->ExceptionRecord->ExceptionInformation[0] == 1 ? "WRITE" : "READ",
                static_cast<unsigned long>(ep->ExceptionRecord->ExceptionInformation[1]));
            if (len > 0) {
                DWORD written = 0;
                WriteFile(hFile, buf, static_cast<DWORD>(len), &written, nullptr);
            }
        }

        __try {
            const uint32_t* stack = reinterpret_cast<const uint32_t*>(ep->ContextRecord->Esp);
            for (int i = 0; i < 12; ++i) {
                len = _snprintf_s(buf, sizeof(buf), _TRUNCATE, "  [ESP+0x%02X] = 0x%08X\r\n", i * 4, stack[i]);
                if (len > 0) {
                    DWORD written = 0;
                    WriteFile(hFile, buf, static_cast<DWORD>(len), &written, nullptr);
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            len = _snprintf_s(buf, sizeof(buf), _TRUNCATE, "  [ESP unreadable]\r\n");
            if (len > 0) {
                DWORD written = 0;
                WriteFile(hFile, buf, static_cast<DWORD>(len), &written, nullptr);
            }
        }

        FlushFileBuffers(hFile);
        CloseHandle(hFile);
    }

    InterlockedExchange(&inHandler, 0);
    return EXCEPTION_CONTINUE_SEARCH;
}

// ============================================================================
// Database Memory & Inspection Helpers
// ============================================================================
static bool IsReadablePtr(const void* ptr, size_t size) {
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

static std::string GetGameFolderPath(const char* filename) {
    char exePath[MAX_PATH] = { 0 };
    GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    std::string dir(exePath);
    size_t pos = dir.find_last_of("\\/");
    if (pos != std::string::npos) {
        dir = dir.substr(0, pos + 1);
    }
    return dir + filename;
}

static uint8_t* GetClubNation(void* outerClub) {
    const uint8_t* clubBytes = reinterpret_cast<const uint8_t*>(outerClub);
    if (!IsReadablePtr(clubBytes, 0x124)) return nullptr;

    uint8_t* nat = *reinterpret_cast<uint8_t* const*>(clubBytes + 0x120);
    if (!IsReadablePtr(nat, 0x18)) return nullptr;

    void* vtable = *reinterpret_cast<void* const*>(nat);
    if (!IsReadablePtr(vtable, 4)) return nullptr;

    int16_t rep   = *reinterpret_cast<const int16_t*>(nat + 0x0E);
    int16_t youth = *reinterpret_cast<const int16_t*>(nat + 0x14);
    if (rep < 100 || rep > 10000 || youth < 1 || youth > 200) {
        return nullptr;
    }
    return nat;
}

static void* Native_GetClubDivision(void* outerClub) {
    if (!IsReadablePtr(outerClub, 8)) return nullptr;
    void** vtable = *reinterpret_cast<void***>(outerClub);
    if (!IsReadablePtr(vtable, 0x64)) return nullptr;
    using GetDivFn = void*(__thiscall*)(void*);
    auto fn = reinterpret_cast<GetDivFn>(vtable[0x60 / 4]);
    if (!IsReadablePtr(reinterpret_cast<const void*>(fn), 4)) return nullptr;
    return fn(outerClub);
}

static int16_t Native_GetClubReputation(void* outerClub) {
    if (!IsReadablePtr(outerClub, 0x70)) return 1500;
    using GetRepFn = int16_t(__thiscall*)(void*);
    auto fn = reinterpret_cast<GetRepFn>(ADDR_CLUB_GET_REP);
    return fn(outerClub);
}

static COMP* ResolveCompBase(void* outer) {
    if (!IsReadablePtr(outer, sizeof(COMP))) return nullptr;

    // 1. Playable divisions embed COMP at +0xA0 (+0x10C reputation)
    if (IsReadablePtr(outer, 0xA0 + sizeof(COMP))) {
        COMP* embeddedA0 = reinterpret_cast<COMP*>(reinterpret_cast<uint8_t*>(outer) + 0xA0);
        if (embeddedA0->reputation >= 1 && embeddedA0->reputation <= 10000 &&
            (embeddedA0->parent_comp == nullptr || IsReadablePtr(embeddedA0->parent_comp, sizeof(COMP))) &&
            (embeddedA0->nation == nullptr || IsReadablePtr(embeddedA0->nation, 0x20))) {
            return embeddedA0;
        }
    }

    // 2. Cups, super cups, continental competitions, and parent leagues are direct COMP*
    COMP* direct = reinterpret_cast<COMP*>(outer);
    if (direct->reputation >= 1 && direct->reputation <= 10000 &&
        (direct->parent_comp == nullptr || IsReadablePtr(direct->parent_comp, sizeof(COMP))) &&
        (direct->nation == nullptr || IsReadablePtr(direct->nation, 0x20))) {
        return direct;
    }

    return nullptr;
}

static int32_t Native_GetCompUID(void* outerComp, COMP* baseComp) {
    // Check baseComp->uid (+0x10 on COMP, which is +0xB0 on outerDiv) FIRST
    if (baseComp != nullptr && IsReadablePtr(baseComp, sizeof(COMP))) {
        if (baseComp->uid > 0 && baseComp->uid < 20000000) {
            return baseComp->uid;
        }
    }
    if (!IsReadablePtr(outerComp, 0xB4)) return 0;
    for (int off : { 0xB0, 0xAC, 0x18, 0x14 }) {
        int32_t val = *reinterpret_cast<int32_t*>(reinterpret_cast<uint8_t*>(outerComp) + off);
        if (val > 0 && val < 20000000) return val;
    }
    return 0;
}

static bool GetClubArray(void*** outRawClubs, int* outClubCnt) {
    if (*reinterpret_cast<uint8_t*>(ADDR_DB_INITIALIZED) == 0) return false;

    uintptr_t clubTable = *reinterpret_cast<uintptr_t*>(ADDR_G_DATABASE + 0x10);
    if (!IsReadablePtr(reinterpret_cast<void*>(clubTable), 8)) return false;

    uintptr_t clubArray = *reinterpret_cast<uintptr_t*>(clubTable + 0x04);
    if (!IsReadablePtr(reinterpret_cast<void*>(clubArray), 12)) return false;

    void** rawClubs = *reinterpret_cast<void***>(clubArray + 0x04);
    int    clubCnt  = *reinterpret_cast<int*>(clubArray + 0x08);
    if (clubCnt <= 0 || clubCnt > 100000) return false;
    if (!IsReadablePtr(rawClubs, static_cast<size_t>(clubCnt) * sizeof(void*))) return false;

    *outRawClubs = rawClubs;
    *outClubCnt  = clubCnt;
    return true;
}

static void* g_FinanceManager = nullptr;

static COMP* ResolveDirectComp(void* ptr) {
    if (!IsReadablePtr(ptr, sizeof(COMP))) return nullptr;

    // 1. Full COMP objects (leagues, cups, continental comps) embed COMP at +0xA0 (+0x10C rep)
    if (IsReadablePtr(ptr, 0xA0 + sizeof(COMP))) {
        COMP* embeddedA0 = reinterpret_cast<COMP*>(reinterpret_cast<uint8_t*>(ptr) + 0xA0);
        if (embeddedA0->reputation >= 1 && embeddedA0->reputation <= 10000 &&
            (embeddedA0->parent_comp == nullptr || IsReadablePtr(embeddedA0->parent_comp, sizeof(COMP))) &&
            (embeddedA0->nation == nullptr || IsReadablePtr(embeddedA0->nation, 0x20))) {
            return embeddedA0;
        }
    }

    // 2. Fallback for compact COMP* structs
    COMP* direct = reinterpret_cast<COMP*>(ptr);
    if (direct->reputation >= 1 && direct->reputation <= 10000 &&
        (direct->parent_comp == nullptr || IsReadablePtr(direct->parent_comp, sizeof(COMP))) &&
        (direct->nation == nullptr || IsReadablePtr(direct->nation, 0x20))) {
        return direct;
    }

    return nullptr;
}

static bool GetAllCompetitions(std::vector<COMP*>& outComps) {
    outComps.clear();
    if (*reinterpret_cast<uint8_t*>(ADDR_DB_INITIALIZED) == 0) return false;

    uintptr_t compMgr = *reinterpret_cast<uintptr_t*>(ADDR_G_DATABASE + 0x2C);
    if (!IsReadablePtr(reinterpret_cast<void*>(compMgr), 8)) return false;

    void* compArray = *reinterpret_cast<void**>(compMgr + 0x04);
    if (!IsReadablePtr(compArray, 12)) return false;

    void** vtable  = *reinterpret_cast<void***>(compArray);
    int    itemCnt = *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(compArray) + 0x08);
    if (!IsReadablePtr(vtable, 0x30) || itemCnt <= 0 || itemCnt > 25000) return false;

    using ArrayGetFn = void*(__thiscall*)(void*, int);
    auto getItem = reinterpret_cast<ArrayGetFn>(vtable[0x2C / 4]);
    if (!IsReadablePtr(reinterpret_cast<const void*>(getItem), 4)) return false;

    std::unordered_set<COMP*> seen;
    for (int i = 0; i < itemCnt; ++i) {
        void* item = getItem(compArray, i);
        COMP* c = ResolveDirectComp(item);
        if (c && c->reputation >= 500 && c->reputation <= 10000) {
            if (seen.insert(c).second) {
                outComps.push_back(c);
            }
        }
    }
    return !outComps.empty();
}



// ============================================================================
// Save State Synchronization & Baseline Reputation Capture
// ============================================================================
static void SyncDatabaseSession(int16_t currentYear) {
    if (*reinterpret_cast<uint8_t*>(ADDR_DB_INITIALIZED) == 0) {
        if (g_TrackedClubArray != nullptr || !g_BaselineCompRep.empty()) {
            g_BaselineCompRep.clear();
            g_BaselineNationRep.clear();
            g_PrevClubRep.clear();
            g_TrackedClubArray  = nullptr;
            g_TrackedClubCount  = 0;
            g_LastProcessedYear = -1;
        }
        return;
    }

    void** rawClubs = nullptr;
    int    clubCnt  = 0;
    if (!GetClubArray(&rawClubs, &clubCnt)) return;

    bool sessionChanged = (rawClubs != g_TrackedClubArray) ||
                          (clubCnt != g_TrackedClubCount) ||
                          (g_LastProcessedYear != -1 && currentYear < g_LastProcessedYear);

    if (sessionChanged) {
        g_BaselineCompRep.clear();
        g_BaselineNationRep.clear();
        g_PrevClubRep.clear();
        g_TrackedClubArray  = rawClubs;
        g_TrackedClubCount  = clubCnt;
        g_LastProcessedYear = -1;
    }

    if (g_BaselineCompRep.empty()) {
        for (int i = 0; i < clubCnt; ++i) {
            void* outerClub = rawClubs[i];
            if (!IsReadablePtr(outerClub, 0x20)) continue;

            int16_t clubRep = Native_GetClubReputation(outerClub);
            if (clubRep > 0 && clubRep <= 10000) {
                g_PrevClubRep[outerClub] = clubRep;
            }

            uint8_t* nat = GetClubNation(outerClub);
            if (nat && g_BaselineNationRep.find(nat) == g_BaselineNationRep.end()) {
                g_BaselineNationRep[nat] = *reinterpret_cast<int16_t*>(nat + 0x0E);
            }
        }

        std::vector<COMP*> allComps;
        if (GetAllCompetitions(allComps)) {
            for (COMP* c : allComps) {
                g_BaselineCompRep[c] = c->reputation;
            }
        }
    }
}
// ============================================================================
// Hook: FUN_0076b520 -> Annual Dynamic League, Cup & Nation Reputation Engine
// ============================================================================
template <typename T>
static inline T ClampVal(T val, T lo, T hi) {
    return (val < lo) ? lo : ((val > hi) ? hi : val);
}

static void RecalculateLeagueReputations(int16_t currentYear) {
    void** rawClubs = nullptr;
    int    clubCnt  = 0;
    if (!GetClubArray(&rawClubs, &clubCnt)) return;

    struct ClubEntry {
        void*   ptr;
        int16_t rep;
        int     delta;
    };

    std::unordered_map<COMP*, std::vector<ClubEntry>>           leagueClubs;
    std::unordered_map<COMP*, void*>                            compToOuter;
    std::unordered_map<COMP*, std::unordered_map<uint8_t*, int>> leagueNationVotes;
    std::vector<std::pair<int, int>>                            eliteClubReps;

    for (int i = 0; i < clubCnt; ++i) {
        void* outerClub = rawClubs[i];
        if (!IsReadablePtr(outerClub, 0x20)) continue;

        int16_t clubRep = Native_GetClubReputation(outerClub);
        int delta = 0;
        if (clubRep > 0 && clubRep <= 10000) {
            auto prevIt = g_PrevClubRep.find(outerClub);
            if (prevIt != g_PrevClubRep.end()) {
                delta = static_cast<int>(clubRep) - static_cast<int>(prevIt->second);
                if (clubRep >= 6000) {
                    eliteClubReps.push_back({ prevIt->second, clubRep });
                }
            }
            g_PrevClubRep[outerClub] = clubRep;
        }

        void* outerDiv   = Native_GetClubDivision(outerClub);
        COMP* targetComp = ResolveCompBase(outerDiv);
        if (!targetComp) continue;

        compToOuter[targetComp] = outerDiv;

        if (clubRep > 0 && clubRep <= 10000) {
            leagueClubs[targetComp].push_back({ outerClub, clubRep, delta });
        }

        uint8_t* nat = GetClubNation(outerClub);
        if (nat != nullptr) {
            leagueNationVotes[targetComp][nat] += 1;
        }
    }

    static std::string repLogPath = GetGameFolderPath("fm07_reputation.log");
    FILE* logFile = nullptr;
    fopen_s(&logFile, repLogPath.c_str(), "w");

    if (logFile) {
        fprintf(logFile, "=== Season Rollover %d (June 25) | Active Divisions: %zu ===\n",
            currentYear, leagueClubs.size());
    }
    
    std::unordered_set<uint8_t*> updatedNations;
    int updatedCount = 0;

    // ========================================================================
    // PASS 1: Active League Divisions & Nation Reputations / Youth Ratings
    // ========================================================================
    for (auto& kv : leagueClubs) {
        COMP* comp = kv.first;
        std::vector<ClubEntry>& clubs = kv.second;
        int count = static_cast<int>(clubs.size());
        if (!IsReadablePtr(comp, sizeof(COMP)) || count < 6 || count > 32) continue;

        int oldRep = comp->reputation;
        if (oldRep < 500 || oldRep > 10000) continue;

        if (g_BaselineCompRep.find(comp) == g_BaselineCompRep.end()) {
            g_BaselineCompRep[comp] = oldRep;
        }

        void*   outerDiv = compToOuter[comp];
        int32_t realUid  = Native_GetCompUID(outerDiv, comp);
        int8_t  divLevel = IsReadablePtr(outerDiv, 0xE6)
            ? *reinterpret_cast<int8_t*>(reinterpret_cast<uint8_t*>(outerDiv) + 0xE4)
            : comp->division_level;

        std::sort(clubs.begin(), clubs.end(), [](const ClubEntry& a, const ClubEntry& b) {
            return a.rep > b.rep;
        });

        double weightedSum = 0.0;
        double totalWeight = 0.0;
        double topDeltaSum = 0.0;
        int eliteCount = std::min(count, 6);

        for (int j = 0; j < count; ++j) {
            double w = (j < eliteCount) ? 3.5 : 1.0;
            weightedSum += static_cast<double>(clubs[j].rep) * w;
            totalWeight += w;
            if (j < eliteCount) {
                topDeltaSum += static_cast<double>(clubs[j].delta);
            }
        }

        double prestigeOffset = (divLevel == 1 || oldRep >= 6500) ? 1350.0 : 850.0;
        double targetRep  = std::min(10000.0, (weightedSum / totalWeight) + prestigeOffset);
        double updatedRep = static_cast<double>(oldRep) + (targetRep - static_cast<double>(oldRep)) * 0.05;

        int euroBonus = 0;
        double avgTopGain = topDeltaSum / static_cast<double>(eliteCount);
        if (avgTopGain > 20.0) {
            double rawBonus = std::min(150.0, (avgTopGain - 20.0) * 1.25);
            euroBonus = static_cast<int>(rawBonus + 0.5);
            updatedRep += static_cast<double>(euroBonus);
        }

        int finalRep = ClampVal(static_cast<int>(updatedRep + 0.5), 500, 10000);
        if (finalRep == oldRep) continue;

        comp->reputation = static_cast<int16_t>(finalRep);
        ++updatedCount;

        uint8_t* nat = nullptr;
        int bestVotes = 0;
        for (const auto& nv : leagueNationVotes[comp]) {
            if (nv.second > bestVotes) {
                bestVotes = nv.second;
                nat = nv.first;
            }
        }

        int oldYouth = 0;
        int newYouth = 0;

        if ((divLevel == 1 || oldRep >= 6500) && nat != nullptr && updatedNations.insert(nat).second) {
            int16_t* natRepPtr   = reinterpret_cast<int16_t*>(nat + 0x0E);
            int16_t* natYouthPtr = reinterpret_cast<int16_t*>(nat + 0x14);

            int oldNatRep = *natRepPtr;
            double updatedNat = static_cast<double>(oldNatRep) +
                                (static_cast<double>(finalRep) - static_cast<double>(oldNatRep)) * 0.10;
            *natRepPtr = static_cast<int16_t>(ClampVal(static_cast<int>(updatedNat + 0.5), 100, 10000));

            oldYouth = *natYouthPtr;
            newYouth = oldYouth;
            double targetYouth = 25.0 + (static_cast<double>(finalRep) / 10000.0) * 140.0;
            double gap = targetYouth - static_cast<double>(oldYouth);

            if (finalRep > oldRep && gap > 4.0) {
                int step = ClampVal(static_cast<int>(gap * 0.06 + 0.5), 1, 2);
                newYouth = ClampVal(oldYouth + step, 15, 195);
            } else if (finalRep < oldRep && gap < -4.0) {
                int step = ClampVal(static_cast<int>(gap * 0.06 - 0.5), -2, -1);
                newYouth = ClampVal(oldYouth + step, 15, 195);
            }
            *natYouthPtr = static_cast<int16_t>(newYouth);
        }

        if (logFile) {
            if (oldYouth > 0 && newYouth != oldYouth) {
                fprintf(
                    logFile,
                    "  [UID %6d | %2d clubs] %4d -> %4d (%+d, Surge +%d) | 1-20: %.2f -> %.2f | Youth: %3d -> %3d (%+d)\n",
                    realUid, count, oldRep, finalRep, finalRep - oldRep, euroBonus,
                    oldRep / 500.0, finalRep / 500.0, oldYouth, newYouth, newYouth - oldYouth
                );
            } else {
                fprintf(
                    logFile,
                    "  [UID %6d | %2d clubs] %4d -> %4d (%+d, Surge +%d) | 1-20: %.2f -> %.2f\n",
                    realUid, count, oldRep, finalRep, finalRep - oldRep, euroBonus,
                    oldRep / 500.0, finalRep / 500.0
                );
            }
        }
    }
    // ========================================================================
    // PASS 2: Scale All Other Competitions (Domestic Cups, Continental, Parent)
    // ========================================================================
    double leagueDeltaSum = 0.0;
    int    leagueDeltaCnt = 0;
    for (const auto& kv : leagueClubs) {
        COMP* c = kv.first;
        auto baseIt = g_BaselineCompRep.find(c);
        if (baseIt != g_BaselineCompRep.end() && baseIt->second > 0) {
            leagueDeltaSum += (static_cast<double>(c->reputation) - static_cast<double>(baseIt->second));
            ++leagueDeltaCnt;
        }
    }
    double avgActiveCompShift = (leagueDeltaCnt > 0) ? (leagueDeltaSum / static_cast<double>(leagueDeltaCnt)) : 0.0;

    std::vector<COMP*> allComps;
    int cupUpdatedCount = 0;

    if (GetAllCompetitions(allComps)) {
        for (COMP* comp : allComps) {
            if (leagueClubs.find(comp) != leagueClubs.end()) continue;

            int oldRep = comp->reputation;
            if (oldRep < 500 || oldRep > 10000) continue;

            if (g_BaselineCompRep.find(comp) == g_BaselineCompRep.end()) {
                g_BaselineCompRep[comp] = oldRep;
            }

            double targetRep = static_cast<double>(oldRep);

            // 1. Parent division averages its active regional child groups
            double childSum = 0.0;
            int childCount = 0;
            for (const auto& kv : leagueClubs) {
                COMP* child = kv.first;
                if (child->parent_comp == comp) {
                    childSum += static_cast<double>(child->reputation);
                    ++childCount;
                }
            }

            if (childCount > 0) {
                targetRep = childSum / static_cast<double>(childCount);
            }
            // 2. Domestic Cup / Super Cup tied to a Nation
            else if (comp->nation != nullptr && IsReadablePtr(comp->nation, 0x20)) {
                int16_t natRep = *reinterpret_cast<int16_t*>(reinterpret_cast<uint8_t*>(comp->nation) + 0x0E);
                if (natRep >= 500 && natRep <= 10000) {
                    double cupCeiling = (oldRep >= 7000) ? 0.95 : 0.82;
                    targetRep = ClampVal(static_cast<double>(natRep) * cupCeiling, 500.0, 10000.0);
                }
            }
            // 3. Continental / International Tournament
            else {
                targetRep = ClampVal(static_cast<double>(oldRep) + avgActiveCompShift, 500.0, 10000.0);
            }

            double diff = targetRep - static_cast<double>(oldRep);
            double updatedRep = static_cast<double>(oldRep) + diff * 0.15;
            int finalRep = ClampVal(static_cast<int>(updatedRep + 0.5), 500, 10000);

            if (finalRep == oldRep && std::fabs(diff) >= 4.0) {
                finalRep = ClampVal(oldRep + (diff > 0.0 ? 1 : -1), 500, 10000);
            }

            if (finalRep != oldRep) {
                comp->reputation = static_cast<int16_t>(finalRep);
                ++cupUpdatedCount;

                if (logFile) {
                    uint8_t* outerPtr = reinterpret_cast<uint8_t*>(comp) - 0xA0;
                    int32_t uid = 0;
                    uint8_t realType = comp->comp_type;
                    if (IsReadablePtr(outerPtr, 0xB0)) {
                        realType = *(outerPtr + 0xA9);
                        void** vt = *reinterpret_cast<void***>(outerPtr);
                        if (IsReadablePtr(vt, 0x14)) {
                            using GetUidFn = int32_t(__thiscall*)(void*);
                            auto fn = reinterpret_cast<GetUidFn>(vt[0x10 / 4]);
                            if (IsReadablePtr(reinterpret_cast<const void*>(fn), 4)) {
                                uid = fn(outerPtr);
                            }
                        }
                    }
                    fprintf(logFile,
                        "  [COMP UID %6d | Type %2d] %4d -> %4d (%+d) | 1-20: %.2f -> %.2f\n",
                        uid, realType, oldRep, finalRep, finalRep - oldRep,
                        oldRep / 500.0, finalRep / 500.0);
                }
            }
        }
    }
}

// ============================================================================
// Hooks: CLUB_FINANCE Income Ledgers -> Dynamic TV, Prize & Sponsor Scaling
// ============================================================================
static int32_t ScaleClubIncome(void* thisFinance, int32_t amount) {
    if (amount <= 0 || !IsReadablePtr(thisFinance, 0x0C) ||
        *reinterpret_cast<uint8_t*>(ADDR_DB_INITIALIZED) == 0) {
        return amount;
    }

    int16_t currentYear = *reinterpret_cast<int16_t*>(ADDR_CURRENT_YEAR);
    SyncDatabaseSession(currentYear);

    void* club = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(thisFinance) + 0x08);
    if (!IsReadablePtr(club, 0x20)) return amount;

    void* outerDiv = Native_GetClubDivision(club);
    COMP* comp     = ResolveCompBase(outerDiv);
    if (!IsReadablePtr(comp, sizeof(COMP))) return amount;

    auto it = g_BaselineCompRep.find(comp);
    if (it != g_BaselineCompRep.end() && it->second >= 500) {
        double ratio = static_cast<double>(comp->reputation) / static_cast<double>(it->second);
        double mult  = ClampVal(ratio * ratio, 0.50, 4.00);
        if (std::fabs(mult - 1.0) >= 0.02) {
            return static_cast<int32_t>(static_cast<double>(amount) * mult + 0.5);
        }
    }
    return amount;
}

static void __fastcall Hooked_AddTVRevenue(void* thisFinance, void* edx, int32_t amount) {
    g_LastHookStage = "Hooked_AddTVRevenue";
    Original_AddTVRevenue(thisFinance, edx, ScaleClubIncome(thisFinance, amount));
    g_LastHookStage = "Idle";
}

static void __fastcall Hooked_AddPrizeMoney(void* thisFinance, void* edx, int32_t amount) {
    g_LastHookStage = "Hooked_AddPrizeMoney";
    Original_AddPrizeMoney(thisFinance, edx, ScaleClubIncome(thisFinance, amount));
    g_LastHookStage = "Idle";
}

static void __fastcall Hooked_AddSponsor(void* thisFinance, void* edx, int32_t amount) {
    g_LastHookStage = "Hooked_AddSponsor";
    Original_AddSponsor(thisFinance, edx, ScaleClubIncome(thisFinance, amount));
    g_LastHookStage = "Idle";
}

static void __fastcall Hooked_FinanceTick(void* thisPtr, void* edx, void* msgArg) {
    g_LastHookStage  = "Hooked_FinanceTick";
    g_FinanceManager = thisPtr;
    Original_FinanceTick(thisPtr, edx, msgArg);

    int16_t currentYear = *reinterpret_cast<int16_t*>(ADDR_CURRENT_YEAR);
    SyncDatabaseSession(currentYear);

    if (*reinterpret_cast<uint8_t*>(ADDR_DB_INITIALIZED) != 0 &&
        GetTickCount() - g_StartupTick >= 15000)
    {
        int16_t dayOfYear = *reinterpret_cast<int16_t*>(ADDR_DAY_OF_YEAR);

        if (dayOfYear >= 175 && currentYear >= 2007 && currentYear != g_LastProcessedYear) {
            g_LastProcessedYear = currentYear;
            RecalculateLeagueReputations(currentYear);
        }
    }

    g_LastHookStage = "Idle";
}

// ============================================================================
// DLL Entry Point
// ============================================================================
BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        g_SelfModule = hModule;
        DisableThreadLibraryCalls(hModule);

        std::string path = GetGameFolderPath("fm07_crash.log");
        strncpy_s(g_CrashLogPath, path.c_str(), _TRUNCATE);

        signal(SIGABRT, OnAbortSignal);
        std::set_terminate(OnTerminate);
        _set_invalid_parameter_handler(OnInvalidParam);
        ULONG stackSize = 16384;
        SetThreadStackGuarantee(&stackSize);
        g_VehHandle = AddVectoredExceptionHandler(1, Fm07VectoredCrashHandler);

        if (MH_Initialize() == MH_OK) {
            LoadFM07Config();
            StartupProfiler::Init();

            if (g_Config.UseZstdCompression) {
                InitSaveHelperHooks();
            }

            if (g_Config.DynamicLeagueRep) {
                MH_CreateHook(
                    reinterpret_cast<LPVOID>(ADDR_FINANCE_TICK),
                    reinterpret_cast<LPVOID>(&Hooked_FinanceTick),
                    reinterpret_cast<LPVOID*>(&Original_FinanceTick)
                );
            }

            if (g_Config.DynamicTVMoney) {
                MH_CreateHook(
                    reinterpret_cast<LPVOID>(ADDR_ADD_TV_REVENUE),
                    reinterpret_cast<LPVOID>(&Hooked_AddTVRevenue),
                    reinterpret_cast<LPVOID*>(&Original_AddTVRevenue)
                );
                MH_CreateHook(
                    reinterpret_cast<LPVOID>(ADDR_ADD_PRIZE_MONEY),
                    reinterpret_cast<LPVOID>(&Hooked_AddPrizeMoney),
                    reinterpret_cast<LPVOID*>(&Original_AddPrizeMoney)
                );
                MH_CreateHook(
                    reinterpret_cast<LPVOID>(ADDR_ADD_SPONSORSHIP),
                    reinterpret_cast<LPVOID>(&Hooked_AddSponsor),
                    reinterpret_cast<LPVOID*>(&Original_AddSponsor)
                );
            }

            InitMediaCrashGuard();
            InitSaveCrashGuard();
            if (g_Config.MediaHelper)                    InitMediaHelperHooks();
            if (g_Config.AutoSplitViewPlay)              InitMatchHelperHooks();
            if (g_Config.PromotedBoardFix)               InitBoardHelperHooks();
            if (g_Config.ShowCAAndPAInProfile)           InitUIHelperHooks();
            if (g_Config.ForceContractExpiryRelease)     InitContractHelperHooks();
            if (g_Config.DisableNegativeTrainingEffects) InitTrainingHelperHooks();
            if (g_Config.UnifiedManagerHiring)           ManagerReputation::InstallHooks();
            LeagueHelper::InstallHooks();
            MatchAI::InstallHooks();
            MH_EnableHook(MH_ALL_HOOKS);
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        MH_DisableHook(MH_ALL_HOOKS);
        if (g_Config.UseZstdCompression) {
            RemoveSaveHelperHooks();
        }
        if (g_Config.ForceContractExpiryRelease)     RemoveContractHelperHooks();
        if (g_Config.DisableNegativeTrainingEffects) RemoveTrainingHelperHooks();
        if (g_Config.UnifiedManagerHiring)           ManagerReputation::RemoveHooks();
        LeagueHelper::RemoveHooks();
        RemoveSaveCrashGuard();
        RemoveUIHelperHooks();
        MatchAI::RemoveHooks();
        StartupProfiler::Shutdown();
        MH_Uninitialize();

        if (g_VehHandle != nullptr) {
            RemoveVectoredExceptionHandler(g_VehHandle);
            g_VehHandle = nullptr;
        }
    }
    return TRUE;
}
