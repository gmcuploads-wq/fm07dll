#define WIN32_LEAN_AND_MEAN
#define ZSTD_STATIC_LINKING_ONLY
#define NOMINMAX
#include <cstdio>
#include <cstdarg>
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
#include "zstd.h"

// ============================================================================
// FM 2007 Address Table (Base address 0x00400000)
// ============================================================================
constexpr uintptr_t ADDR_WRITE_COMPRESSED = 0x00E1B030;
constexpr uintptr_t ADDR_READ_COMPRESSED  = 0x00E1B240;

constexpr uintptr_t ADDR_GET_UNCOMP_SIZE  = 0x00DDFF00; // FUN_00ddff00
constexpr uintptr_t ADDR_WRITE_UINT32     = 0x00DDC2B0; // FUN_00ddc2b0
constexpr uintptr_t ADDR_READ_UINT32      = 0x00DDBEF0; // FUN_00ddbef0

// Dynamic Reputation & Finance Addresses (Verified from Ghidra)
constexpr uintptr_t ADDR_G_DATABASE       = 0x0183FE98; // DAT_0183fe98
constexpr uintptr_t ADDR_DAY_OF_YEAR      = 0x0183FFD8; // short (0..364)
constexpr uintptr_t ADDR_CURRENT_YEAR     = 0x0183FFDA; // short (e.g. 2007)
constexpr uintptr_t ADDR_FINANCE_TICK     = 0x0076B520; // FINANCE_MANAGER::receive_message

// Zstandard frame magic number (little-endian: 28 B5 2F FD)
constexpr uint32_t ZSTD_MAGIC = 0xFD2FB528;
constexpr int ZSTD_COMPRESSION_LEVEL = 2;
constexpr int ZSTD_WORKER_THREADS    = 0;

// ============================================================================
// Sports Interactive Internal Stream & Database Structs (Verified from Ghidra)
// ============================================================================
#pragma pack(push, 1)
struct SI_CompressorContext {
    uint8_t* inBuffer;      // +0x00
    uint8_t* outBuffer;     // +0x04
    int32_t  inBufSize;     // +0x08
    int32_t  outBufSize;    // +0x0C
    uint8_t  isCompressed;  // +0x10
    uint8_t  pad[3];
    void (__cdecl* progressCallback)(); // +0x14
};

struct SI_Stream {
    void** vtable;          // +0x00
    int32_t* vbptr;         // +0x04
    void** writeVtable;     // +0x08
};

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
    int16_t   youth_rating;   // +0x1E
    uint8_t   pad_20[0x0C];
    SI_String name;           // +0x2C
    SI_String short_name;     // +0x3C
};

struct COMP {
    uint8_t   pad_00[0x18];
    int32_t   uid;            // +0x18
    uint8_t   pad_1c[0x14];
    SI_String name;           // +0x30 (Full competition name, verified in 00bd32b0)
    SI_String short_name;     // +0x40 (Short competition name, verified in 00bd32b0)
    NATION*   nation;         // +0x54 (NATION* pointer, verified in 00bd32b0)
    COMP*     parent_comp;    // +0x58 (Parent COMP* if split/sub-division)
    uint8_t   pad_5c[0x10];
    int16_t   reputation;     // +0x6C (1..10000, verified in 00bd32b0)
    int8_t    comp_type;      // +0x6F
    int8_t    division_level; // +0x70
    uint8_t   pad_71[0x0B];
}; // Total size: 0x7C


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
// Virtual Method Dispatch Helpers (Verified from Ghidra Vtable Offsets)
// ============================================================================
static inline bool Stream_Read(SI_Stream* stream, void* dst, int32_t len) {
    using ReadFn = char(__thiscall*)(void*, void*, int32_t);
    auto fn = reinterpret_cast<ReadFn>(stream->vtable[2]);
    return fn(stream, dst, len) != 0;
}

static inline bool Stream_Write(SI_Stream* stream, const void* src, int32_t len) {
    void* writeSubObj = reinterpret_cast<uint8_t*>(stream) + 8;
    using WriteFn = char(__thiscall*)(void*, const void*, int32_t);
    auto fn = reinterpret_cast<WriteFn>(stream->writeVtable[1]);
    return fn(writeSubObj, src, len) != 0;
}

static inline void** GetVirtualBaseVtable(SI_Stream* stream) {
    int32_t vbOffset = stream->vbptr[1];
    uint8_t* baseObj = reinterpret_cast<uint8_t*>(stream) + 4 + vbOffset;
    return *reinterpret_cast<void***>(baseObj);
}

static inline uint32_t Stream_Tell(SI_Stream* stream) {
    void** vbVtable = GetVirtualBaseVtable(stream);
    using TellFn = uint32_t(__thiscall*)(void*);
    int32_t vbOffset = stream->vbptr[1];
    void* baseObj = reinterpret_cast<uint8_t*>(stream) + 4 + vbOffset;
    return reinterpret_cast<TellFn>(vbVtable[4])(baseObj);
}

static inline void Stream_Seek(SI_Stream* stream, uint32_t pos) {
    void** vbVtable = GetVirtualBaseVtable(stream);
    using SeekFn = void(__thiscall*)(void*, uint32_t);
    int32_t vbOffset = stream->vbptr[1];
    void* baseObj = reinterpret_cast<uint8_t*>(stream) + 4 + vbOffset;
    reinterpret_cast<SeekFn>(vbVtable[3])(baseObj, pos);
}

// ============================================================================
// Verified Register Wrappers (Matched to 00e1b04a, 00e1b06e, and 00e1b268)
// ============================================================================
static int32_t Call_GetUncompressedSize(SI_Stream* srcStream) {
    int32_t result = 0;
    __asm {
        mov ecx, srcStream
        mov eax, ADDR_GET_UNCOMP_SIZE
        call eax
        mov result, eax
    }
    return result;
}

static bool Call_WriteUint32(SI_Stream* dstStream, uint32_t value) {
    uint8_t ok = 0;
    void* writeSubObj = reinterpret_cast<uint8_t*>(dstStream) + 8;
    __asm {
        mov ecx, writeSubObj
        push value
        mov eax, ADDR_WRITE_UINT32
        call eax
        mov ok, al
    }
    return ok != 0;
}

static bool Call_ReadUint32(SI_Stream* srcStream, uint32_t* outValue) {
    uint8_t ok = 0;
    __asm {
        mov ecx, srcStream
        push outValue
        mov eax, ADDR_READ_UINT32
        call eax
        mov ok, al
    }
    return ok != 0;
}

// ============================================================================
// Original Function Trampolines
// ============================================================================
using WriteCompressed_t = uint32_t(__thiscall*)(SI_CompressorContext*, SI_Stream*, SI_Stream*);
using ReadCompressed_t  = bool(__thiscall*)(SI_CompressorContext*, SI_Stream*, SI_Stream*);
// 1. Update the function pointer typedef:
using FinanceTick_t = void(__fastcall*)(void* thisPtr, void* edx, void* msgArg);

WriteCompressed_t Original_WriteCompressed = nullptr;
ReadCompressed_t  Original_ReadCompressed  = nullptr;
FinanceTick_t     Original_FinanceTick     = nullptr;

// ============================================================================
// Hook 1: FUN_00e1b030 -> Fast Multi-Threaded Zstandard Stream Compression
// ============================================================================
static volatile const char* g_LastHookStage = "None";
uint32_t __fastcall Hooked_WriteCompressed(
    SI_CompressorContext* thisPtr,
    void* /*edx*/,
    SI_Stream* dstStream,
    SI_Stream* srcStream)
{
    g_LastHookStage = "Hooked_WriteCompressed";
    if (thisPtr->isCompressed == 0) {
        return Original_WriteCompressed(thisPtr, dstStream, srcStream);
    }

    int32_t totalUncompressed = Call_GetUncompressedSize(srcStream);
    if (totalUncompressed < 65536) {
    return Original_WriteCompressed(thisPtr, dstStream, srcStream);
    }

    uint32_t headerPos = Stream_Tell(dstStream);

    if (!Call_WriteUint32(dstStream, static_cast<uint32_t>(totalUncompressed))) {
        return 0;
    }
    if (totalUncompressed == 0) {
        return 1;
    }

    ZSTD_CCtx* cctx = ZSTD_createCCtx();
    if (!cctx) {
        return 0;
    }
    ZSTD_CCtx_setParameter(cctx, ZSTD_c_compressionLevel, ZSTD_COMPRESSION_LEVEL);
    ZSTD_CCtx_setParameter(cctx, ZSTD_c_nbWorkers, ZSTD_WORKER_THREADS);

    int32_t remaining = totalUncompressed;
    int chunkCounter = 0;
    bool success = true;

    while (remaining > 0) {
        int32_t chunkLen = (remaining < thisPtr->inBufSize) ? remaining : thisPtr->inBufSize;
        remaining -= chunkLen;

        if (!Stream_Read(srcStream, thisPtr->inBuffer, chunkLen)) {
            success = false;
            break;
        }

        ZSTD_inBuffer input = { thisPtr->inBuffer, static_cast<size_t>(chunkLen), 0 };
        ZSTD_EndDirective mode = (remaining == 0) ? ZSTD_e_end : ZSTD_e_continue;

        bool finished = false;
        while (!finished) {
            ZSTD_outBuffer output = { thisPtr->outBuffer, static_cast<size_t>(thisPtr->outBufSize), 0 };
            size_t ret = ZSTD_compressStream2(cctx, &output, &input, mode);
            if (ZSTD_isError(ret)) {
                success = false;
                break;
            }

            if (output.pos > 0) {
                if (!Stream_Write(dstStream, thisPtr->outBuffer, static_cast<int32_t>(output.pos))) {
                    success = false;
                    break;
                }
            }

            finished = (mode == ZSTD_e_end) ? (ret == 0) : (input.pos == input.size);
        }

        if (!success) break;

        if (thisPtr->progressCallback && ((++chunkCounter & 15) == 0 || remaining == 0)) {
            thisPtr->progressCallback();
        }
    }

    ZSTD_freeCCtx(cctx);
    if (!success) {
        return 0;
    }

    uint32_t endPos = Stream_Tell(dstStream);
    uint32_t compressedBytes = endPos - headerPos - 4;
    Stream_Seek(dstStream, headerPos);
    Call_WriteUint32(dstStream, compressedBytes);
    Stream_Seek(dstStream, endPos);

    return 1;
}

// ============================================================================
// Hook 2: FUN_00e1b240 -> Zstandard Stream Decompression (with Zlib Fallback)
// ============================================================================
bool __fastcall Hooked_ReadCompressed(
    SI_CompressorContext* thisPtr,
    void* /*edx*/,
    SI_Stream* srcStream,
    SI_Stream* dstStream)
{
    g_LastHookStage = "Hooked_ReadCompressed";
    if (thisPtr->isCompressed == 0) {
        return Original_ReadCompressed(thisPtr, srcStream, dstStream);
    }

    uint32_t startPos = Stream_Tell(srcStream);

    uint32_t compressedSize = 0;
    if (!Call_ReadUint32(srcStream, &compressedSize)) {
        return false;
    }
    if (compressedSize == 0) {
        if (thisPtr->progressCallback) thisPtr->progressCallback();
        return true;
    }

    if (compressedSize >= 4) {
uint32_t magic = 0;
if (!Stream_Read(srcStream, &magic, 4)) {
return false;
}
Stream_Seek(srcStream, startPos + 4);
if (magic != ZSTD_MAGIC) {
Stream_Seek(srcStream, startPos);
return Original_ReadCompressed(thisPtr, srcStream, dstStream);
}
} else {
Stream_Seek(srcStream, startPos);
return Original_ReadCompressed(thisPtr, srcStream, dstStream);
}
if (thisPtr->progressCallback) {
thisPtr->progressCallback();
}
ZSTD_DCtx* dctx = ZSTD_createDCtx();
if (!dctx) {
return false;
}
uint32_t remaining = compressedSize;
bool success = true;
while (remaining > 0) {
int32_t chunkLen = (remaining < static_cast<uint32_t>(thisPtr->inBufSize))
? static_cast<int32_t>(remaining)
: thisPtr->inBufSize;
remaining -= chunkLen;
if (!Stream_Read(srcStream, thisPtr->inBuffer, chunkLen)) {
success = false;
break;
}
ZSTD_inBuffer input = { thisPtr->inBuffer, static_cast<size_t>(chunkLen), 0 };
while (input.pos < input.size) {
ZSTD_outBuffer output = { thisPtr->outBuffer, static_cast<size_t>(thisPtr->outBufSize), 0 };
size_t ret = ZSTD_decompressStream(dctx, &output, &input);
if (ZSTD_isError(ret)) {
success = false;
break;
}
if (output.pos > 0) {
if (!Stream_Write(dstStream, thisPtr->outBuffer, static_cast<int32_t>(output.pos))) {
success = false;
break;
}
}
}
if (!success) break;
}
ZSTD_freeDCtx(dctx);
return success;
}
// ============================================================================
// Hook 3: FUN_0076b520 -> Annual Dynamic League & Nation Reputation Engine
// ============================================================================
static int16_t g_LastProcessedYear = -1;

static std::string GetSIStringUTF8(const SI_String& str) {
    if (!str.data || str.length <= 0 || str.length > 256) {
        return "Unknown";
    }
    int utf8Len = WideCharToMultiByte(
        CP_UTF8, 0,
        str.data, str.length,
        nullptr, 0, nullptr, nullptr
    );
    if (utf8Len <= 0) return "Unknown";

    std::string result(utf8Len, '\0');
    WideCharToMultiByte(
        CP_UTF8, 0,
        str.data, str.length,
        &result[0], utf8Len, nullptr, nullptr
    );
    return result;
}

constexpr uintptr_t ADDR_DB_INITIALIZED   = 0x0183FFEC; // uint8_t (1 when DB is fully loaded)

static bool IsReadablePtr(const void* ptr, size_t bytes = 4) {
    if (!ptr || reinterpret_cast<uintptr_t>(ptr) < 0x10000) return false;
    return !IsBadReadPtr(ptr, bytes);
}

static DWORD g_StartupTick = GetTickCount();

static float GetClubLatestUefaCoeff(const CLUB* club) {
    if (!IsReadablePtr(club, sizeof(CLUB)) || !club->uefa_coeff_list || club->uefa_coeff_cnt == 0 || club->uefa_coeff_cnt > 5) {
        return 0.0f;
    }
    // Check that the SI_Array actually has >= 1 element at (+0x08) before calling get(0)!
    if (!IsReadablePtr(club->uefa_coeff_list, 12)) return 0.0f;
    int arrayCount = *reinterpret_cast<const int*>(reinterpret_cast<const uint8_t*>(club->uefa_coeff_list) + 0x08);
    if (arrayCount <= 0 || arrayCount > 5) return 0.0f;

    void** vtable = *reinterpret_cast<void***>(club->uefa_coeff_list);
    if (!IsReadablePtr(vtable, 0x30)) return 0.0f;

    using GetCoeffFn = float*(__thiscall*)(void*, int);
    auto fn = reinterpret_cast<GetCoeffFn>(vtable[0x2C / 4]);
    if (!IsReadablePtr(reinterpret_cast<const void*>(fn), 4)) return 0.0f;

    float* latestPtr = fn(club->uefa_coeff_list, 0);
    if (!IsReadablePtr(latestPtr, sizeof(float))) return 0.0f;

    float pts = *latestPtr;
    if (pts < 0.0f || pts > 100.0f) return 0.0f;
    return pts;
}

static std::string GetGameFolderLogPath(const char* filename) {
    char exePath[MAX_PATH] = { 0 };
    GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    std::string dir(exePath);
    size_t pos = dir.find_last_of("\\/");
    if (pos != std::string::npos) {
        dir = dir.substr(0, pos + 1);
    }
    return dir + filename;
}

static void WriteDebugLine(const char* fmt, ...) {
    static std::string logPath = GetGameFolderLogPath("fm07_reputation.log");
    FILE* f = nullptr;
    fopen_s(&f, logPath.c_str(), "a");
    if (f) {
        va_list args;
        va_start(args, fmt);
        vfprintf(f, fmt, args);
        va_end(args);
        fclose(f);
    }
}

template <typename T>
static T* ResolveVirtualBase(void* outer) {
    if (!IsReadablePtr(outer, 8)) return nullptr;
    int32_t* vbptr = *reinterpret_cast<int32_t**>(reinterpret_cast<uint8_t*>(outer) + 4);
    if (!IsReadablePtr(vbptr, 8)) return nullptr;
    int32_t vbOffset = vbptr[1];
    if (vbOffset <= 0 || vbOffset > 0x1000) return nullptr;
    uint8_t* basePtr = reinterpret_cast<uint8_t*>(outer) + 4 + vbOffset;
    if (!IsReadablePtr(basePtr, 0x74)) return nullptr;
    return reinterpret_cast<T*>(basePtr);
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
    using GetRepFn = int16_t(__fastcall*)(void*);
    auto fn = reinterpret_cast<GetRepFn>(0x00B55D50);
    return fn(outerClub);
}

static COMP* ResolveCompBase(void* outer) {
    if (!IsReadablePtr(outer, 0x74)) return nullptr;

    int32_t* vbptr = *reinterpret_cast<int32_t**>(reinterpret_cast<uint8_t*>(outer) + 4);
    if (IsReadablePtr(vbptr, 20)) {
        for (int slot = 1; slot <= 4; ++slot) {
            int32_t off = vbptr[slot];
            if (off > 0 && off <= 0x800) {
                COMP* candidate = reinterpret_cast<COMP*>(reinterpret_cast<uint8_t*>(outer) + 4 + off);
                if (IsReadablePtr(candidate, 0x72) &&
                    candidate->reputation >= 1 && candidate->reputation <= 10000 &&
                    (candidate->parent_comp == nullptr || IsReadablePtr(candidate->parent_comp, 0x72)) &&
                    (candidate->nation == nullptr || IsReadablePtr(candidate->nation, 0x20))) {
                    return candidate;
                }
            }
        }
    }

    COMP* direct = reinterpret_cast<COMP*>(outer);
    if (direct->reputation >= 1 && direct->reputation <= 10000 &&
        (direct->parent_comp == nullptr || IsReadablePtr(direct->parent_comp, 0x72)) &&
        (direct->nation == nullptr || IsReadablePtr(direct->nation, 0x20))) {
        return direct;
    }

    return nullptr;
}

static void RecalculateLeagueReputations(int16_t currentYear) {
    if (*reinterpret_cast<uint8_t*>(ADDR_DB_INITIALIZED) == 0) return;

    uintptr_t clubTable = *reinterpret_cast<uintptr_t*>(ADDR_G_DATABASE + 0x10);
    uintptr_t compTable = *reinterpret_cast<uintptr_t*>(ADDR_G_DATABASE + 0x14);
    if (!IsReadablePtr(reinterpret_cast<void*>(clubTable), 8) ||
        !IsReadablePtr(reinterpret_cast<void*>(compTable), 8)) {
        WriteDebugLine("[DIAG] Invalid clubTable (0x%08X) or compTable (0x%08X)\n", clubTable, compTable);
        return;
    }

    uintptr_t clubArray = *reinterpret_cast<uintptr_t*>(clubTable + 0x04);
    uintptr_t compArray = *reinterpret_cast<uintptr_t*>(compTable + 0x04);
    if (!IsReadablePtr(reinterpret_cast<void*>(clubArray), 12) ||
        !IsReadablePtr(reinterpret_cast<void*>(compArray), 12)) return;

    void** rawClubs = *reinterpret_cast<void***>(clubArray + 0x04);
    int    clubCnt  = *reinterpret_cast<int*>(clubArray + 0x08);
    void** rawComps = *reinterpret_cast<void***>(compArray + 0x04);
    int    compCnt  = *reinterpret_cast<int*>(compArray + 0x08);
    if (!IsReadablePtr(rawClubs, 4) || !IsReadablePtr(rawComps, 4) || clubCnt <= 0 || compCnt <= 0) return;

        for (int i = 0; i < clubCnt; ++i) {
        void* d = Native_GetClubDivision(rawClubs[i]);
        if (IsReadablePtr(d, 0x100)) {
            int32_t* vb = *reinterpret_cast<int32_t**>(reinterpret_cast<uint8_t*>(d) + 4);
            WriteDebugLine("[DIV DUMP] outerDiv=0x%p | vbptr=0x%p | vb[0..3]=%d,%d,%d,%d\n",
                d, vb,
                IsReadablePtr(vb, 16) ? vb[0] : -1,
                IsReadablePtr(vb, 16) ? vb[1] : -1,
                IsReadablePtr(vb, 16) ? vb[2] : -1,
                IsReadablePtr(vb, 16) ? vb[3] : -1);
            for (int off = 0x00; off <= 0x180; off += 2) {
                if (!IsReadablePtr(reinterpret_cast<uint8_t*>(d) + off, 2)) break;
                int16_t v = *reinterpret_cast<int16_t*>(reinterpret_cast<uint8_t*>(d) + off);
                if (v >= 1000 && v <= 9999) {
                    WriteDebugLine("  +0x%03X = %d\n", off, v);
                }
            }
            break;
        }
    }

    // 1. Group club reputations & UEFA coefficient points directly by outerDiv (COMP*)
       // Change map types right above the loop to COMP*:
    std::unordered_map<COMP*, std::vector<int>> leagueClubReps;
    std::unordered_map<COMP*, double>           leagueUefaSum;
    std::unordered_map<COMP*, int>              leagueEuroClubs;

    for (int i = 0; i < clubCnt; ++i) {
        void* outerClub  = rawClubs[i];
        void* outerDiv   = Native_GetClubDivision(outerClub);
        COMP* targetComp = ResolveCompBase(outerDiv);
        if (!targetComp) continue;

        if (targetComp->parent_comp != nullptr && IsReadablePtr(targetComp->parent_comp, 0x72)) {
            targetComp = targetComp->parent_comp;
        }

        int16_t clubRep = Native_GetClubReputation(outerClub);
        if (clubRep > 0 && clubRep <= 10000) {
            leagueClubReps[targetComp].push_back(clubRep);
        }

        const CLUB* baseClub = ResolveVirtualBase<CLUB>(outerClub);
        float uefaPts = GetClubLatestUefaCoeff(baseClub);
        if (uefaPts > 0.0f) {
            leagueUefaSum[targetComp] += static_cast<double>(uefaPts);
            leagueEuroClubs[targetComp] += 1;
        }
    }

    static std::string repLogPath = GetGameFolderLogPath("fm07_reputation.log");
    FILE* logFile = nullptr;
    fopen_s(&logFile, repLogPath.c_str(), "a");

    if (logFile) {
        fprintf(logFile, "=== Season Rollover %d (June 25) | Active Divisions: %zu ===\n",
            currentYear, leagueClubReps.size());
    }

        // 2. Recalculate reputation for each of the 214 active divisions directly from leagueClubReps
    int updatedCount = 0;
    for (auto& kv : leagueClubReps) {
        COMP* comp = kv.first;
        std::vector<int>& reps = kv.second;
        int count = static_cast<int>(reps.size());
        if (!IsReadablePtr(comp, 0x72) || comp->parent_comp != nullptr || count < 4) continue;

        int oldRep = comp->reputation;
        if (oldRep <= 0 || oldRep > 10000) continue;

        std::sort(reps.begin(), reps.end(), std::greater<int>());

        double weightedSum = 0.0;
        double totalWeight = 0.0;
        int topHalf = count / 2;
        if (topHalf < 1) topHalf = 1;

        for (int j = 0; j < count; ++j) {
            double w = (j < topHalf) ? 1.5 : 1.0;
            weightedSum += static_cast<double>(reps[j]) * w;
            totalWeight += w;
        }

        double targetRep  = weightedSum / totalWeight;
        double updatedRep = static_cast<double>(oldRep) + (targetRep - static_cast<double>(oldRep)) * 0.15;

        int euroBonus = 0;
        int euroClubs = leagueEuroClubs[comp];
        if (euroClubs > 0) {
            double avgUefaPts = leagueUefaSum[comp] / static_cast<double>(euroClubs);
            if (avgUefaPts > 6.0) {
                double rawBonus = (avgUefaPts - 6.0) * 12.0;
                if (rawBonus > 150.0) rawBonus = 150.0;
                euroBonus = static_cast<int>(rawBonus + 0.5);
                updatedRep += static_cast<double>(euroBonus);
            }
        }

        int finalRep = static_cast<int>(updatedRep + 0.5);
        if (finalRep < 100)   finalRep = 100;
        if (finalRep > 10000) finalRep = 10000;

        if (finalRep != oldRep) {
            comp->reputation = static_cast<int16_t>(finalRep);
            ++updatedCount;

            int oldNationRep = 0;
            int newNationRep = 0;
            if (comp->division_level == 1 && IsReadablePtr(comp->nation, 0x44)) {
                NATION* nat = comp->nation;
                if (nat->reputation > 0 && nat->reputation <= 10000) {
                    oldNationRep = nat->reputation;
                    double targetNat  = static_cast<double>(finalRep);
                    double updatedNat = static_cast<double>(oldNationRep) + (targetNat - static_cast<double>(oldNationRep)) * 0.10;
                    newNationRep = static_cast<int>(updatedNat + 0.5);
                    if (newNationRep < 100)   newNationRep = 100;
                    if (newNationRep > 10000) newNationRep = 10000;
                    nat->reputation = static_cast<int16_t>(newNationRep);
                }
            }

            if (logFile) {
                std::string compName = GetSIStringUTF8(comp->name);
                if (oldNationRep > 0 && newNationRep != oldNationRep) {
                    fprintf(
                        logFile,
                        "  [UID %6d | %-30s | %2d clubs] %4d -> %4d (%+d, UEFA +%d) | 1-20: %.2f -> %.2f | Nation: %4d -> %4d\n",
                        comp->uid,
                        compName.c_str(),
                        count,
                        oldRep,
                        finalRep,
                        finalRep - oldRep,
                        euroBonus,
                        oldRep / 500.0,
                        finalRep / 500.0,
                        oldNationRep,
                        newNationRep
                    );
                } else {
                    fprintf(
                        logFile,
                        "  [UID %6d | %-30s | %2d clubs] %4d -> %4d (%+d, UEFA +%d) | 1-20: %.2f -> %.2f\n",
                        comp->uid,
                        compName.c_str(),
                        count,
                        oldRep,
                        finalRep,
                        finalRep - oldRep,
                        euroBonus,
                        oldRep / 500.0,
                        finalRep / 500.0
                    );
                }
            }
        }
    }

    // Propagate updated parent league reputation down to all child stages/groups
    for (int i = 0; i < compCnt; ++i) {
        COMP* child = ResolveCompBase(rawComps[i]);
        if (child && child->parent_comp != nullptr && IsReadablePtr(child->parent_comp, 0x72)) {
            child->reputation = child->parent_comp->reputation;
        }
    }

    if (logFile) {
        fprintf(logFile, "Total leagues updated: %d\n\n", updatedCount);
        fclose(logFile);
    }
}

static bool g_LoggedStartupDiag = false;

void __fastcall Hooked_FinanceTick(void* thisPtr, void* edx, void* msgArg) {
    g_LastHookStage = "Hooked_FinanceTick";
    Original_FinanceTick(thisPtr, edx, msgArg);

    uint8_t dbInit      = *reinterpret_cast<uint8_t*>(ADDR_DB_INITIALIZED);
    int16_t currentYear = *reinterpret_cast<int16_t*>(ADDR_CURRENT_YEAR);
    int16_t dayOfYear   = *reinterpret_cast<int16_t*>(ADDR_DAY_OF_YEAR);

    if (!g_LoggedStartupDiag && GetTickCount() - g_StartupTick >= 15000) {
        g_LoggedStartupDiag = true;
        uintptr_t db0 = *reinterpret_cast<uintptr_t*>(ADDR_G_DATABASE);
        uintptr_t t10 = *reinterpret_cast<uintptr_t*>(ADDR_G_DATABASE + 0x10);
        uintptr_t t14 = *reinterpret_cast<uintptr_t*>(ADDR_G_DATABASE + 0x14);
        WriteDebugLine(
            "[DIAG] Hook active | dbInit=%u | year=%d | day=%d | db0=0x%08X | +0x10=0x%08X | +0x14=0x%08X\n",
            dbInit, currentYear, dayOfYear, db0, t10, t14
        );
    }

    if (dbInit == 0) return;
    if (GetTickCount() - g_StartupTick < 15000) return;

    // Run once per season starting at the end of the 2006/07 season (June 25, 2007)
    if (dayOfYear >= 175 && currentYear >= 2007 && currentYear != g_LastProcessedYear) {
        g_LastProcessedYear = currentYear;
        RecalculateLeagueReputations(currentYear);
    }
}

// ============================================================================
// Crash Diagnostic Logger (Writes exact EIP & last active hook to fm07_crash.log)
// ============================================================================

static LONG WINAPI Fm07CrashHandler(EXCEPTION_POINTERS* ep) {
    if (ep && ep->ExceptionRecord) {
        DWORD code = ep->ExceptionRecord->ExceptionCode;
        // Only log fatal hardware crashes (Access Violation, Stack Overflow, Divide by Zero)
        if (code == EXCEPTION_ACCESS_VIOLATION ||
            code == EXCEPTION_STACK_OVERFLOW ||
            code == EXCEPTION_INT_DIVIDE_BY_ZERO)
        {
            FILE* f = nullptr;
            fopen_s(&f, "fm07_crash.log", "a");
            if (f) {
                fprintf(f, "Exception Code : 0x%08lX\n", code);
                fprintf(f, "Crash EIP      : 0x%08lX\n", reinterpret_cast<uintptr_t>(ep->ExceptionRecord->ExceptionAddress));
                fprintf(f, "Last Hook Stage: %s\n", g_LastHookStage ? g_LastHookStage : "Unknown");
                if (ep->ExceptionRecord->NumberParameters >= 2) {
                    fprintf(f, "Access Type    : %s at 0x%08lX\n\n",
                        ep->ExceptionRecord->ExceptionInformation[0] == 1 ? "WRITE" : "READ",
                        static_cast<uintptr_t>(ep->ExceptionRecord->ExceptionInformation[1]));
                }
                fclose(f);
            }
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

extern "C" __declspec(dllexport) HRESULT WINAPI DirectSoundCreate(
    const void* pcGuidDevice,
    void** ppDS,
    void* pUnkOuter)
{
    static HMODULE realDsound = LoadLibraryW(LR"(C:\Windows\System32\dsound.dll)");
    using DirectSoundCreate_t = HRESULT(WINAPI*)(const void*, void**, void*);
    static auto realFn = realDsound
        ? reinterpret_cast<DirectSoundCreate_t>(GetProcAddress(realDsound, "DirectSoundCreate"))
        : nullptr;
    return realFn ? realFn(pcGuidDevice, ppDS, pUnkOuter) : E_FAIL;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        AddVectoredExceptionHandler(1, Fm07CrashHandler);

        if (MH_Initialize() == MH_OK) {
            MH_CreateHook(
                reinterpret_cast<LPVOID>(ADDR_WRITE_COMPRESSED),
                reinterpret_cast<LPVOID>(&Hooked_WriteCompressed),
                reinterpret_cast<LPVOID*>(&Original_WriteCompressed)
            );
            MH_CreateHook(
                reinterpret_cast<LPVOID>(ADDR_READ_COMPRESSED),
                reinterpret_cast<LPVOID>(&Hooked_ReadCompressed),
                reinterpret_cast<LPVOID*>(&Original_ReadCompressed)
            );
            MH_CreateHook(
                reinterpret_cast<LPVOID>(ADDR_FINANCE_TICK),
                reinterpret_cast<LPVOID>(&Hooked_FinanceTick),
                reinterpret_cast<LPVOID*>(&Original_FinanceTick)
            );
            MH_EnableHook(MH_ALL_HOOKS);
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        MH_DisableHook(MH_ALL_HOOKS);
        MH_Uninitialize();
    }
    return TRUE;
}
