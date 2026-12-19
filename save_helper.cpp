#include "save_helper.h"
#include "MinHook.h"
#include "zstd.h"
#include "config.h"
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <intrin.h>

#pragma intrinsic(_ReturnAddress)

// Move SI_CompressorContext, SI_Stream, ADDR_WRITE_COMPRESSED (0x00E1B030),
// ADDR_READ_COMPRESSED (0x00E1B240), and Stream_* helpers here from dllmain.cpp.

static void LogSaveChunk(uintptr_t callerAddr, int32_t uncompSize, uint32_t compSize, const uint8_t* preview, int previewLen) {
    FILE* f = nullptr;
    fopen_s(&f, "fm07_save_profile.log", "a");
    if (!f) return;

    fprintf(f, "Caller: 0x%08X | Uncompressed: %9d bytes | Zstd: %8u bytes | Header: ",
            static_cast<unsigned int>(callerAddr), uncompSize, compSize);

    for (int i = 0; i < previewLen; ++i) {
        fprintf(f, "%02X ", preview[i]);
    }
    fprintf(f, " | ASCII: ");
    for (int i = 0; i < previewLen; ++i) {
        char c = (preview[i] >= 32 && preview[i] <= 126) ? static_cast<char>(preview[i]) : '.';
        fputc(c, f);
    }
    fprintf(f, "\n");
    fclose(f);
}
