# Save Compression & Bloat Reduction Memory Map

Image Base `0x00400000`

---

## 1. Save / Load Stream Compression (`0x00E1B030` & `0x00E1B240`)

| Address | Signature | Purpose |
| :--- | :--- | :--- |
| `0x00E1B030` | `uint32_t __thiscall FUN_00e1b030(SI_CompressorContext* ctx, SI_Stream* dst, SI_Stream* src)` | `WriteCompressedStream` — hooked in `save_helper.cpp` to compress streams `>= 64 KB` with Zstandard (`level 3`, frame magic `0xFD2FB528`). |
| `0x00E1B240` | `bool __thiscall FUN_00e1b240(SI_CompressorContext* ctx, SI_Stream* dst, SI_Stream* src)` | `ReadCompressedStream` — peeks first 4 bytes; decompresses via Zstd if `0xFD2FB528`, else falls back to native `zlib`. |
| `0x00DDFF00` | `int32_t __thiscall FUN_00ddff00(SI_Stream* stream)` | `GetUncompressedSize` |
| `0x00DDC2B0` | `bool __thiscall FUN_00ddc2b0(SI_Stream* stream, uint32_t val)` | `StreamWriteUint32` |
| `0x00DDBEF0` | `bool __thiscall FUN_00ddbef0(SI_Stream* stream, uint32_t* outVal)` | `StreamReadUint32` |

---

## 2. Save Game Orchestration & Match Replay (`.msa`) Pruning

| Address | Signature / Symbol | Purpose |
| :--- | :--- | :--- |
| `0x0046ED40` | `uint32_t __thiscall FUN_0046ed40(void* game, int p2, int p3, char p4, char p5, uint8_t* p6)` | `GAME::save_game` — 38-stage (`0x00..0x25`) save state machine driven by `DAT_01623ab4` (`0x01623AB4`). Stage `0x05` checks `game + 0x3143` (`fm_strip_news`); stage `0x25` (`'%'`) packs `.msa` replay archives into the `.fm` container. |
| `0x0046D610` | `uint32_t __thiscall FUN_0046d610(...)` | `GAME::load_game` — extracts `.msa` replay sub-archives from the `.fm` save into `%TEMP%`. |
| `0x00DE4FB0` | `void __thiscall FUN_00de4fb0(void* thisPtr, void* dir, void* ext, void* list, int p4, int p5, int p6)` | `CollectFilesByExtension` (`RET 0x18`) — hooked in `save_helper.cpp` to skip collecting `DAT_01840eb0` (`".msa"`) when called from `0x0046FF62` (return address `0x0046FF67`), stripping cached `pks_*.msa` 2D match replays (~45 MB savings). |
| `0x01840EB0` | `DAT_01840eb0` | Global `SI_AnsiString` holding `".msa"` (`0x0137B2CC`). |
