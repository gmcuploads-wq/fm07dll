#define WIN32_LEAN_AND_MEAN
#define ZSTD_STATIC_LINKING_ONLY
#define NOMINMAX
#include <cstdio>
#include <string>
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <vector>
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

// Dynamic League Reputation Addresses (Verified from Ghidra)
constexpr uintptr_t ADDR_G_DATABASE       = 0x0183FE98; // DAT_0183fe98
constexpr uintptr_t ADDR_DAY_OF_YEAR      = 0x0183FFD8; // short (0..364)
constexpr uintptr_t ADDR_CURRENT_YEAR     = 0x0183FFDA; // short (e.g. 2007)
constexpr uintptr_t ADDR_FINANCE_TICK     = 0x0076B520; // FINANCE_MANAGER::receive_message

// Zstandard frame magic number (little-endian: 28 B5 2F FD)
constexpr uint32_t ZSTD_MAGIC = 0xFD2FB528;
constexpr int ZSTD_COMPRESSION_LEVEL = 2; // Fast & compact speed-to-size sweet spot
constexpr int ZSTD_WORKER_THREADS    = 4; // Parallel compression across 4 CPU threads

// ============================================================================
// Sports Interactive Internal Stream & Database Structs (Verified from Ghidra)
// ============================================================================
#pragma pack(push, 1)
struct SI_CompressorContext {
    uint8_t* inBuffer;      // +0x00 (*param_1)
    uint8_t* outBuffer;     // +0x04 (param_1[1])
    int32_t  inBufSize;     // +0x08 (param_1[2])
    int32_t  outBufSize;    // +0x0C (param_1[3])
    uint8_t  isCompressed;  // +0x10 ((char)param_1[4])
    uint8_t  pad[3];
    void (__cdecl* progressCallback)(); // +0x14 (param_1[5])
};

struct SI_Stream {
    void** vtable;          // +0x00: vtable[2] (+0x08) = Read(void* buf, int len)
    int32_t* vbptr;         // +0x04: virtual base table pointer
    void** writeVtable;     // +0x08: writeVtable[1] (+0x04) = Write(void* buf, int len)
};

struct SI_String {
    void*          vtable;    // +0x00
    const wchar_t* data;      // +0x04 (UTF-16 wide string buffer)
    int32_t        length;    // +0x08
    int32_t        capacity;  // +0x0C
}; // 0x10 bytes

struct COMP {
    uint8_t   pad_00[0x18];
    int32_t   uid;            // +0x18
    uint8_t   pad_1c[0x08];
    SI_String name;           // +0x24 (Full competition name)
    SI_String short_name;     // +0x34 (Short competition name)
    uint8_t   pad_44[0x0C];
    void*     nation;         // +0x50 (NATION* pointer)
    void*     continent;      // +0x54 (CONTINENT* pointer)
    COMP*     parent_comp;    // +0x58 (Parent COMP* if split/sub-division)
    uint8_t   pad_5c[0x10];
    int16_t   reputation;     // +0x6C (1..10000)
    int8_t    comp_type;      // +0x6F
    int8_t    division_level; // +0x70
    uint8_t   pad_71[0x0B];
}; // Total size: 0x7C
#pragma pack(pop)

struct CLUB {
    uint8_t  pad_00[0x18];
    int32_t  uid;            // +0x18
    uint8_t  pad_1c[0xC0];
    COMP*    division;       // +0xDC
    uint8_t  pad_e0[0x0C];
    int16_t  reputation;     // +0xEC (1..10000)
};

// ============================================================================
// Virtual Method Dispatch Helpers (Verified from Ghidra Vtable Offsets)
// ============================================================================
static inline bool Stream_Read(SI_Stream* stream, void* dst, int32_t len) {
    using ReadFn = char(__thiscall*)(void*, void*, int32_t);
    auto fn = reinterpret_cast<ReadFn>(stream->vtable[2]); // +0x08
    return fn(stream, dst, len) != 0;
}

static inline bool Stream_Write(SI_Stream* stream, const void* src, int32_t len) {
    void* writeSubObj = reinterpret_cast<uint8_t*>(stream) + 8;
    using WriteFn = char(__thiscall*)(void*, const void*, int32_t);
    auto fn = reinterpret_cast<WriteFn>(stream->writeVtable[1]); // +0x04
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
    return reinterpret_cast<TellFn>(vbVtable[4])(baseObj); // +0x10
}

static inline void Stream_Seek(SI_Stream* stream, uint32_t pos) {
    void** vbVtable = GetVirtualBaseVtable(stream);
    using SeekFn = void(__thiscall*)(void*, uint32_t);
    int32_t vbOffset = stream->vbptr[1];
    void* baseObj = reinterpret_cast<uint8_t*>(stream) + 4 + vbOffset;
    reinterpret_cast<SeekFn>(vbVtable[3])(baseObj, pos); // +0x0C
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
    void* writeSubObj = reinterpret_cast<uint8_t*>(dstStream) + 8; // LEA ECX, [EBP + 0x8]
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
using FinanceTick_t     = void(__fastcall*)(void* thisPtr, void* edx);

WriteCompressed_t Original_WriteCompressed = nullptr;
ReadCompressed_t  Original_ReadCompressed  = nullptr;
FinanceTick_t     Original_FinanceTick     = nullptr;

// ============================================================================
// Hook 1: FUN_00e1b030 -> Fast Multi-Threaded Zstandard Stream Compression
// ============================================================================
uint32_t __fastcall Hooked_WriteCompressed(
    SI_CompressorContext* thisPtr,
    void* /*edx*/,
    SI_Stream* dstStream,
    SI_Stream* srcStream)
{
    if (thisPtr->isCompressed == 0) {
        return Original_WriteCompressed(thisPtr, dstStream, srcStream);
    }

    int32_t totalUncompressed = Call_GetUncompressedSize(srcStream);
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

        // Throttle UI progress bar updates to every 16 chunks to avoid GDI repaint bottlenecks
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
// Hook 3: FUN_0076b520 -> Annual Dynamic League Reputation Recalculation
// ============================================================================
static int16_t g_LastProcessedYear = -1;
static std::string GetCompNameUTF8(const COMP* comp) {
    if (!comp || !comp->name.data || comp->name.length <= 0 || comp->name.length > 256) {
        return "Unknown Competition";
    }
    int utf8Len = WideCharToMultiByte(
        CP_UTF8, 0,
        comp->name.data, comp->name.length,
        nullptr, 0, nullptr, nullptr
    );
    if (utf8Len <= 0) return "Unknown Competition";

    std::string result(utf8Len, '\0');
    WideCharToMultiByte(
        CP_UTF8, 0,
        comp->name.data, comp->name.length,
        &result[0], utf8Len, nullptr, nullptr
    );
    return result;
}
static int16_t g_LastProcessedYear = -1;

static void RecalculateLeagueReputations(int16_t currentYear) {
    uintptr_t clubTable = *(uintptr_t*)(ADDR_G_DATABASE + 0x10);
    uintptr_t compTable = *(uintptr_t*)(ADDR_G_DATABASE + 0x14);
    if (!clubTable || !compTable) return;

    uintptr_t clubArray = *(uintptr_t*)(clubTable + 0x04);
    uintptr_t compArray = *(uintptr_t*)(compTable + 0x04);
    if (!clubArray || !compArray) return;

    CLUB** clubs   = *(CLUB***)(clubArray + 0x04);
    int    clubCnt = *(int*)(clubArray + 0x08);
    COMP** comps   = *(COMP***)(compArray + 0x04);
    int    compCnt = *(int*)(compArray + 0x08);
    if (!clubs || !comps || clubCnt <= 0 || compCnt <= 0) return;

    // 1. Group club reputations into their root league (rolling child stages up to parent_comp)
    std::vector<std::vector<int>> leagueClubReps(compCnt);
    for (int i = 0; i < clubCnt; ++i) {
        CLUB* c = clubs[i];
        if (!c || !c->division) continue;

        COMP* targetComp = c->division;
        if (targetComp->parent_comp != nullptr) {
            targetComp = targetComp->parent_comp;
        }

        int compIdx = targetComp->uid;
        if (compIdx >= 0 && compIdx < compCnt && comps[compIdx] == targetComp) {
            if (c->reputation > 0 && c->reputation <= 10000) {
                leagueClubReps[compIdx].push_back(c->reputation);
            }
        }
    }

    FILE* logFile = nullptr;
    fopen_s(&logFile, "fm07_reputation.log", "a");
    if (logFile) {
        fprintf(logFile, "=== Season Rollover %d (June 25) ===\n", currentYear);
    }

    // 2. Recalculate reputation for each root domestic league
    int updatedCount = 0;
    for (int i = 0; i < compCnt; ++i) {
        COMP* comp = comps[i];
        std::vector<int>& reps = leagueClubReps[i];
        int count = static_cast<int>(reps.size());
        if (!comp || comp->parent_comp != nullptr || count < 4) continue;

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
        int    oldRep     = comp->reputation;
        double updatedRep = static_cast<double>(oldRep) + (targetRep - static_cast<double>(oldRep)) * 0.15;

        int finalRep = static_cast<int>(updatedRep + 0.5);
        if (finalRep < 100)   finalRep = 100;
        if (finalRep > 10000) finalRep = 10000;

        if (finalRep != oldRep) {
            comp->reputation = static_cast<int16_t>(finalRep);
            ++updatedCount;
            if (logFile) {
                std::string compName = GetCompNameUTF8(comp);
                fprintf(
                    logFile,
                    "  [UID %4d | %-32s | %2d clubs] %4d -> %4d (%+d) | 1-20 Scale: %.2f -> %.2f\n",
                    comp->uid,
                    compName.c_str(),
                    count,
                    oldRep,
                    finalRep,
                    finalRep - oldRep,
                    oldRep / 500.0,
                    finalRep / 500.0
                );
            }
        }
    }

    // 3. Propagate updated parent league reputation down to all child stages/groups
    for (int i = 0; i < compCnt; ++i) {
        COMP* comp = comps[i];
        if (comp && comp->parent_comp != nullptr) {
            comp->reputation = comp->parent_comp->reputation;
        }
    }

    if (logFile) {
        fprintf(logFile, "Total leagues updated: %d\n\n", updatedCount);
        fclose(logFile);
    }
}

void __fastcall Hooked_FinanceTick(void* thisPtr, void* edx) {
    Original_FinanceTick(thisPtr, edx);

    int16_t currentYear = *(int16_t*)ADDR_CURRENT_YEAR;
    int16_t dayOfYear   = *(int16_t*)ADDR_DAY_OF_YEAR;

    // Exact June 25 trigger (day 175) prevents post-reload double-triggering
    if (dayOfYear == 175 && currentYear > 2006 && currentYear != g_LastProcessedYear) {
        g_LastProcessedYear = currentYear;
        RecalculateLeagueReputations(currentYear);
    }
}

// ============================================================================
// DirectSoundCreate Proxy Forwarder (Loads 32-bit SysWOW64/System32 dsound.dll)
// ============================================================================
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
