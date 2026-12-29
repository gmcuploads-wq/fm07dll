#define WIN32_LEAN_AND_MEAN
#define ZSTD_STATIC_LINKING_ONLY
#define NOMINMAX
#include "save_helper.h"
#include "MinHook.h"
#include "zstd.h"
#include "config.h"
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <intrin.h>

#pragma intrinsic(_ReturnAddress)

// ============================================================================
// FM 2007 Serialization & Compression Addresses (Base 0x00400000)
// ============================================================================
constexpr uintptr_t ADDR_WRITE_COMPRESSED        = 0x00E1B030; // FUN_00e1b030
constexpr uintptr_t ADDR_READ_COMPRESSED         = 0x00E1B240; // FUN_00e1b240
constexpr uintptr_t ADDR_COLLECT_FILES           = 0x00DE4FB0; // FUN_00de4fb0 (__thiscall, 6 stack args -> RET 0x18)
constexpr uintptr_t ADDR_EXT_MSA                 = 0x01840EB0; // DAT_01840eb0 (".msa")
constexpr uintptr_t ADDR_RET_AFTER_MSA_COLLECT   = 0x0046FF67; // return address right after CALL 0x00de4fb0

constexpr uintptr_t ADDR_GET_UNCOMP_SIZE         = 0x00DDFF00; // FUN_00ddff00
constexpr uintptr_t ADDR_WRITE_UINT32            = 0x00DDC2B0; // FUN_00ddc2b0
constexpr uintptr_t ADDR_READ_UINT32             = 0x00DDBEF0; // FUN_00ddbef0
constexpr uintptr_t ADDR_SERIALIZE_DB_OBJ_REF    = 0x00B0FD30; // FUN_00b0fd30 (__stdcall, 2 args)
constexpr uintptr_t ADDR_SERIALIZE_COMP_REF      = 0x00B23E60; // __thiscall uint32_t SerializeCompRef(void* thisPtr, void* compPtr, void* stream, uint8_t flags)
constexpr uintptr_t ADDR_SAVE_NEWS_ITEM          = 0x005FF7C0; // FUN_005ff7c0 (__thiscall, 1 arg -> RET 4)
constexpr uintptr_t ADDR_SEND_NEWS_TO_UNEMPLOYED = 0x007FFAE0; // FUN_007ffae0 (__thiscall, 1 stack arg -> RET 4)
constexpr uintptr_t ADDR_SEND_NEWS_TO_HUMANS     = 0x00800990; // FUN_00800990 (__thiscall, 3 args -> RET 0x0C)
constexpr uintptr_t VTABLE_MANAGER_APPT_NEWS     = 0x0104D614; // PTR_FUN_0104d614 (FUN_00609070 news class)

// Zstandard frame magic number (little-endian: 28 B5 2F FD)
constexpr uint32_t ZSTD_MAGIC                    = 0xFD2FB528;
constexpr int      ZSTD_DEFAULT_LEVEL            = 3;
constexpr int      ZSTD_WORKER_THREADS           = 0;

// ============================================================================
// Sports Interactive Stream & Compressor Structs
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
    void**   vtable;        // +0x00
    int32_t* vbptr;         // +0x04
    void**   writeVtable;   // +0x08
};
#pragma pack(pop)

using WriteCompressed_t   = uint32_t(__thiscall*)(SI_CompressorContext*, SI_Stream*, SI_Stream*);
using ReadCompressed_t    = bool(__thiscall*)(SI_CompressorContext*, SI_Stream*, SI_Stream*);
// Verified from disassembly at 0x00DE4FF2: RET 0x18 (6 stack arguments)
using CollectFiles_t      = void(__thiscall*)(void* thisPtr, uint32_t* outOk, void* ext, int* list, int p4, int p5, uint8_t p6);
using GetUncompSize_t     = int32_t(__thiscall*)(SI_Stream* srcStream);
using WriteUint32_t       = uint8_t(__thiscall*)(void* writeSubObj, uint32_t value);
using ReadUint32_t        = uint8_t(__thiscall*)(SI_Stream* srcStream, uint32_t* outValue);
using SerializeDbObjRef_t = uint8_t(__stdcall*)(void* dbObj, void* stream);
using SaveNewsItem_t      = uint8_t(__fastcall*)(uint8_t* newsItem, void* edx, void* stream);
using SerializeCompRef_t  = uint32_t(__thiscall*)(void* thisPtr, void* compPtr, void* stream, uint8_t flags);
using SendNewsToHumans_t  = uint8_t(__fastcall*)(void* thisPtr, void* edx, void* newsItem, void* club, char priority);
using SendNewsToUnemployed_t = uint32_t(__fastcall*)(void* thisPtr, void* edx, void* newsItem);

static WriteCompressed_t  Original_WriteCompressed  = nullptr;
static ReadCompressed_t   Original_ReadCompressed   = nullptr;
static CollectFiles_t     Original_CollectFiles     = nullptr;

static const GetUncompSize_t Native_GetUncompressedSize = reinterpret_cast<GetUncompSize_t>(ADDR_GET_UNCOMP_SIZE);
static const WriteUint32_t   Native_WriteUint32         = reinterpret_cast<WriteUint32_t>(ADDR_WRITE_UINT32);
static const ReadUint32_t    Native_ReadUint32          = reinterpret_cast<ReadUint32_t>(ADDR_READ_UINT32);
static SerializeDbObjRef_t Original_SerializeDbObjRef = nullptr;
static SaveNewsItem_t      Original_SaveNewsItem      = nullptr;
static SendNewsToHumans_t  Original_SendNewsToHumans  = nullptr;
static SendNewsToUnemployed_t Original_SendNewsToUnemployed = nullptr;
SerializeCompRef_t         Original_SerializeCompRef  = nullptr;

// ============================================================================
// Stream & Native Call Helpers
// ============================================================================
static inline bool HasValidScratchBuffers(const SI_CompressorContext* ctx) {
    return ctx != nullptr &&
           ctx->inBuffer != nullptr && ctx->inBufSize > 0 &&
           ctx->outBuffer != nullptr && ctx->outBufSize > 0;
}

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

static inline int32_t Call_GetUncompressedSize(SI_Stream* srcStream) {
    return Native_GetUncompressedSize(srcStream);
}

static inline bool Call_WriteUint32(SI_Stream* dstStream, uint32_t value) {
    void* writeSubObj = reinterpret_cast<uint8_t*>(dstStream) + 8;
    return Native_WriteUint32(writeSubObj, value) != 0;
}

static inline bool Call_ReadUint32(SI_Stream* srcStream, uint32_t* outValue) {
    return Native_ReadUint32(srcStream, outValue) != 0;
}

static inline int GetConfiguredCompressionLevel() {
    int lvl = g_Config.ZstdCompressionLevel;
    if (lvl < 1 || lvl > 22) {
        return ZSTD_DEFAULT_LEVEL;
    }
    return lvl;
}

// ============================================================================
// Hook 1: FUN_00de4fb0 -> Skip Packing .msa Match Replays During Save
// ============================================================================
static void __fastcall Hooked_CollectFiles(
    void* thisPtr,
    void* /*edx*/,
    uint32_t* outOk,
    void* ext,
    int* list,
    int p4,
    int p5,
    uint8_t p6)
{
    uintptr_t retAddr = reinterpret_cast<uintptr_t>(_ReturnAddress());
    if (retAddr == ADDR_RET_AFTER_MSA_COLLECT &&
        reinterpret_cast<uintptr_t>(ext) == ADDR_EXT_MSA)
    {
        if (outOk != nullptr) {
            *outOk = 1; // Matches 00de4fdd: MOV dword ptr [EAX], 0x1
        }
        return; // Skip collecting .msa match replay archives during save stage '%'
    }

    Original_CollectFiles(thisPtr, outOk, ext, list, p4, p5, p6);
}

// ============================================================================
// Hook 2: FUN_00e1b030 -> Zstandard Stream Compression
// ============================================================================
static uint32_t __fastcall Hooked_WriteCompressed(
    SI_CompressorContext* thisPtr,
    void* /*edx*/,
    SI_Stream* dstStream,
    SI_Stream* srcStream)
{
    if (!thisPtr || !dstStream || !srcStream ||
        thisPtr->isCompressed == 0 ||
        !HasValidScratchBuffers(thisPtr))
    {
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

    ZSTD_CCtx* cctx = ZSTD_createCCtx();
    if (!cctx) {
        return 0;
    }
    ZSTD_CCtx_setParameter(cctx, ZSTD_c_compressionLevel, GetConfiguredCompressionLevel());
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
    if (endPos < headerPos + 4) {
        return 0;
    }

    uint32_t compressedBytes = endPos - headerPos - 4;
    Stream_Seek(dstStream, headerPos);
    if (!Call_WriteUint32(dstStream, compressedBytes)) {
        return 0;
    }
    Stream_Seek(dstStream, endPos);

    return 1;
}

// ============================================================================
// Hook 3: FUN_00e1b240 -> Zstandard Stream Decompression (with Zlib Fallback)
// ============================================================================
static bool __fastcall Hooked_ReadCompressed(
    SI_CompressorContext* thisPtr,
    void* /*edx*/,
    SI_Stream* srcStream,
    SI_Stream* dstStream)
{
    if (!thisPtr || !srcStream || !dstStream ||
        thisPtr->isCompressed == 0 ||
        !HasValidScratchBuffers(thisPtr))
    {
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
    int chunkCounter = 0;
    bool success = true;
    size_t lastRet = 1;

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
            size_t prevInPos = input.pos;
            lastRet = ZSTD_decompressStream(dctx, &output, &input);
            if (ZSTD_isError(lastRet)) {
                success = false;
                break;
            }
            if (output.pos > 0) {
                if (!Stream_Write(dstStream, thisPtr->outBuffer, static_cast<int32_t>(output.pos))) {
                    success = false;
                    break;
                }
            }
            if (input.pos == prevInPos && output.pos == 0) {
                success = false; // Prevent infinite loop on stalled stream
                break;
            }
        }
        if (!success) break;

        if (thisPtr->progressCallback && ((++chunkCounter & 15) == 0 || remaining == 0)) {
            thisPtr->progressCallback();
        }
    }

    ZSTD_freeDCtx(dctx);

    // Ensure the Zstd frame actually reached its end-of-frame marker (lastRet == 0)
    return success && (lastRet == 0);
}

// ============================================================================
// Hook 4: Guard Stale/Freed Database Object Pointers & Uninitialized News
// ============================================================================
static inline bool IsValidDbObjectPtr(void* obj) {
    if (obj == nullptr) return false;
    uintptr_t addr = reinterpret_cast<uintptr_t>(obj);
    if (addr < 0x00100000 || addr > 0x7FFEFFFF || (addr & 0x3) != 0) return false;

    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(obj, &mbi, sizeof(mbi)) == 0 || mbi.State != MEM_COMMIT) return false;

    DWORD prot = mbi.Protect & 0xFF;
    if (prot != PAGE_READONLY && prot != PAGE_READWRITE && prot != PAGE_WRITECOPY &&
        prot != PAGE_EXECUTE_READ && prot != PAGE_EXECUTE_READWRITE && prot != PAGE_EXECUTE_WRITECOPY) {
        return false;
    }

    uintptr_t vtable = *reinterpret_cast<uintptr_t*>(obj);
    return (vtable >= 0x01000000 && vtable <= 0x01600000 && (vtable & 0x3) == 0);
}

static uint8_t __stdcall Hooked_SerializeDbObjectRef(void* dbObj, void* stream) {
    if (dbObj != nullptr && !IsValidDbObjectPtr(dbObj)) {
        dbObj = nullptr;
    }
    return Original_SerializeDbObjRef(dbObj, stream);
}

static uint32_t __fastcall Hooked_SerializeCompRef(
    void* thisPtr,
    void* /*edx*/,
    void* compPtr,
    void* stream,
    uint8_t flags)
{
    if (compPtr != nullptr && !IsValidDbObjectPtr(compPtr)) {
        compPtr = nullptr;
    }
    return Original_SerializeCompRef(thisPtr, compPtr, stream, flags);
}

static uint8_t __fastcall Hooked_SaveNewsItem(uint8_t* newsItem, void* edx, void* stream) {
    if (newsItem != nullptr && IsValidDbObjectPtr(newsItem)) {
        uintptr_t vtable = *reinterpret_cast<uintptr_t*>(newsItem);
        if (vtable == VTABLE_MANAGER_APPT_NEWS) {
            constexpr size_t kPtrOffsets[] = { 0x13C, 0x148, 0x14C, 0x154, 0x164, 0x170 };
            for (size_t off : kPtrOffsets) {
                void** fieldPtr = reinterpret_cast<void**>(newsItem + off);
                if (*fieldPtr != nullptr && !IsValidDbObjectPtr(*fieldPtr)) {
                    *fieldPtr = nullptr;
                }
            }
        }
    }
    return Original_SaveNewsItem(newsItem, edx, stream);
}

static uint8_t __fastcall Hooked_SendNewsToHumans(
    void* thisPtr,
    void* /*edx*/,
    void* newsItem,
    void* club,
    char priority)
{
    if (newsItem != nullptr && IsValidDbObjectPtr(newsItem)) {
        uintptr_t vtable = *reinterpret_cast<uintptr_t*>(newsItem);
        if (vtable == VTABLE_MANAGER_APPT_NEWS) {
            void* newsClub   = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(newsItem) + 0x28);
            void* newsPerson = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(newsItem) + 0x30);
            if (newsClub == nullptr || newsPerson == nullptr) {
                return 0; // Suppress uninitialized ManagerAppointmentNews when FUN_0060c800 aborted early
            }
        }
    }
    return Original_SendNewsToHumans(thisPtr, nullptr, newsItem, club, priority);
}

static inline bool IsBrokenManagerApptNews(void* newsItem) {
    if (newsItem == nullptr || !IsValidDbObjectPtr(newsItem)) {
        return false;
    }
    uintptr_t vtable = *reinterpret_cast<uintptr_t*>(newsItem);
    if (vtable != VTABLE_MANAGER_APPT_NEWS) {
        return false;
    }
    void* newsClub   = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(newsItem) + 0x28);
    void* newsPerson = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(newsItem) + 0x30);
    return (newsClub == nullptr || newsPerson == nullptr);
}

static uint32_t __fastcall Hooked_SendNewsToUnemployed(
    void* thisPtr,
    void* /*edx*/,
    void* newsItem)
{
    if (IsBrokenManagerApptNews(newsItem)) {
        return 1; // Matches FUN_007ffae0 return value (AL = 1) without queuing to unemployed humans
    }
    return Original_SendNewsToUnemployed(thisPtr, nullptr, newsItem);
}

// ============================================================================
// Public Init / Cleanup
// ============================================================================
void InitSaveHelperHooks() {
    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_COLLECT_FILES),
        reinterpret_cast<LPVOID>(&Hooked_CollectFiles),
        reinterpret_cast<LPVOID*>(&Original_CollectFiles)
    );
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
}

void RemoveSaveHelperHooks() {
    if (Original_CollectFiles) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_COLLECT_FILES));
        Original_CollectFiles = nullptr;
    }
    if (Original_WriteCompressed) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_WRITE_COMPRESSED));
        Original_WriteCompressed = nullptr;
    }
    if (Original_ReadCompressed) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_READ_COMPRESSED));
        Original_ReadCompressed = nullptr;
    }
}

void InitSaveCrashGuard() {
    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_SERIALIZE_COMP_REF),
        reinterpret_cast<LPVOID>(&Hooked_SerializeCompRef),
        reinterpret_cast<LPVOID*>(&Original_SerializeCompRef)
    );
    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_SAVE_NEWS_ITEM),
        reinterpret_cast<LPVOID>(&Hooked_SaveNewsItem),
        reinterpret_cast<LPVOID*>(&Original_SaveNewsItem)
    );
    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_SEND_NEWS_TO_HUMANS),
        reinterpret_cast<LPVOID>(&Hooked_SendNewsToHumans),
        reinterpret_cast<LPVOID*>(&Original_SendNewsToHumans)
    );
    MH_CreateHook(
    reinterpret_cast<LPVOID>(ADDR_SEND_NEWS_TO_UNEMPLOYED),
    reinterpret_cast<LPVOID>(&Hooked_SendNewsToUnemployed),
    reinterpret_cast<LPVOID*>(&Original_SendNewsToUnemployed)
    );
}

void RemoveSaveCrashGuard() {
    if (Original_SerializeCompRef) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_SERIALIZE_COMP_REF));
        Original_SerializeCompRef = nullptr;
    }
    if (Original_SaveNewsItem) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_SAVE_NEWS_ITEM));
        Original_SaveNewsItem = nullptr;
    }
    if (Original_SendNewsToHumans) {
        MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_SEND_NEWS_TO_HUMANS));
        Original_SendNewsToHumans = nullptr;
    }
    if (Original_SendNewsToUnemployed) {
    MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_SEND_NEWS_TO_UNEMPLOYED));
    Original_SendNewsToUnemployed = nullptr;
    }
}
