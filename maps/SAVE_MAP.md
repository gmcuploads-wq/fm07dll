# Save Compression Memory Map

Image Base `0x00400000`

---

## 1. Save / Load Stream Compression (`0x00E1B030` & `0x00E1B240`)

| Address | Signature | Purpose |
| :--- | :--- | :--- |
| `0x00E1B030` | `bool __thiscall FUN_00e1b030(void* ctx, void* dstStream, void* srcStream)` | `WriteCompressedStream` — hooked to compress streams `>= 64 KB` with Zstandard (`level 2`, frame magic `0xFD2FB528`). |
| `0x00E1B240` | `bool __thiscall FUN_00e1b240(void* ctx, void* dstStream, void* srcStream)` | `ReadCompressedStream` — peeks first 4 bytes; decompresses via Zstd if `0xFD2FB528`, else falls back to native `zlib`. |
| `0x00DDFF00` | `uint32_t __thiscall FUN_00ddff00(void* stream)` | `GetUncompressedSize` |
| `0x00DDC2B0` | `bool __thiscall FUN_00ddc2b0(void* stream, uint32_t val)` | `StreamWriteUint32` |
| `0x00DDBEF0` | `bool __thiscall FUN_00ddbef0(void* stream, uint32_t* outVal)` | `StreamReadUint32` |
