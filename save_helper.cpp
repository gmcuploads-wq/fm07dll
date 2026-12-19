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

// ============================================================================
// FM 2007 Serialization & Save Addresses (Base 0x00400000)
// ============================================================================
constexpr uintptr_t ADDR_WRITE_COMPRESSED = 0x00E1B030; // FUN_00e1b030
constexpr uintptr_t ADDR_READ_COMPRESSED  = 0x00E1B240; // FUN_00e1b240
constexpr uintptr_t ADDR_GAME_SAVE        = 0x0046ED40; // FUN_0046ed40 (GAME::save_game)
constexpr uintptr_t ADDR_SAVE_STAGE       = 0x01623AB4; // DAT_01623ab4 (save state machine stage)
constexpr uintptr_t ADDR_EXT_MSA          = 0x01840EB0; // DAT_01840eb0 (SI_String ".msa")

constexpr uintptr_t ADDR_GET_UNCOMP_SIZE  = 0x00DDFF00; // FUN_00ddff00
constexpr uintptr_t ADDR_WRITE_UINT32     = 0x00DDC2B0; // FUN_00ddc2b0
constexpr uintptr_t ADDR_READ_UINT32      = 0x00DDBEF0; // FUN_00ddbef0

// Zstandard frame magic number (little-endian: 28 B5 2F FD)
constexpr uint32_t ZSTD_MAGIC             = 0xFD2FB528;
constexpr int      ZSTD_COMPRESSION_LEVEL = 6;
constexpr int      ZSTD_WORKER_THREADS    = 0;

// ============================================================================
// Sports Interactive Stream, String & Compressor Structs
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

struct SI_SaveString {
    void*          vtable;    // +0x00
    const wchar_t* data;      // +0x04
    int32_t        length;    // +0x08
    int32_t        capacity;  // +0x0C
};
#pragma pack(pop)

using WriteCompressed_t = uint32_t(__thiscall*)(SI_CompressorContext*, SI_Stream*, SI_Stream*);
using ReadCompressed_t  = bool(__thiscall*)(SI_CompressorContext*, SI_Stream*, SI_Stream*);
using GameSave_t        = uint32_t(__thiscall*)(uintptr_t thisPtr, int p2, int p3, char p4, char p5, uint8_t* p6);

static WriteCompressed_t Original_WriteCompressed = nullptr;
static ReadCompressed_t  Original_ReadCompressed  = nullptr;
static GameSave_t        Original_GameSave        = nullptr;

// ============================================================================
// Stream & Native Call Helpers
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
// Hook 1: FUN_0046ed40 -> Built-In News Strip & Skip Packing .msa Replays
// ============================================================================
static uint32_t __fastcall Hooked_GameSave(
    uintptr_t thisPtr,
    void* /*edx*/,
    int param_2,
    int param_3,
    char param_4,
    char param_5,
    uint8_t* param_6)
{
    uint8_t saveStage = *reinterpret_cast<uint8_t*>(ADDR_SAVE_STAGE);

    // Enable Sports Interactive's native fm_strip_news flag (+0x3143) before stage 5
    if (saveStage <= 5) {
        *reinterpret_cast<uint8_t*>(thisPtr + 0x3143) = 1;
    }

    // At stage '%' (0x25), temporarily point DAT_01840eb0 (".msa") to a dummy extension
    // so FUN_00de4fb0 finds 0 .msa files in %TEMP% and skips packing replays into the save.
    if (saveStage == '%') {
        auto* extStr = reinterpret_cast<SI_SaveString*>(ADDR_EXT_MSA);
        const wchar_t* origData = extStr->data;
        int32_t origLen         = extStr->length;

        static const wchar_t kSkipExt[] = L".skip_msa";
        extStr->data   = kSkipExt;
        extStr->length = 9;

        uint32_t res = Original_GameSave(thisPtr, param_2, param_3, param_4, param_5, param_6);

        extStr->data   = origData;
        extStr->length = origLen;
        return res;
    }

    return Original_GameSave(thisPtr, param_2, param_3, param_4, param_5, param_6);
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
// Hook 3: FUN_00e1b240 -> Zstandard Stream Decompression (with Zlib Fallback)
// ============================================================================
static bool __fastcall Hooked_ReadCompressed(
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
// Public Init / Cleanup
// ============================================================================
void InitSaveHelperHooks() {
    MH_CreateHook(
        reinterpret_cast<LPVOID>(ADDR_GAME_SAVE),
        reinterpret_cast<LPVOID>(&Hooked_GameSave),
        reinterpret_cast<LPVOID*>(&Original_GameSave)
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
    MH_DisableHook(reinterpret_cast<LPVOID>(ADDR_GAME_SAVE));
    MH_DisableHook(reinterpret_cast<LPVOID>(ADDR_WRITE_COMPRESSED));
    MH_DisableHook(reinterpret_cast<LPVOID>(ADDR_READ_COMPRESSED));
}
