# Economy, Reputation & Save Compression Memory Map

Verified against `fm.exe` (`v7.0.2`, Image Base `0x00400000`).

---

## 1. Save / Load Stream Compression (`0x00E1B030` & `0x00E1B240`)

| Address | Signature | Purpose |
| :--- | :--- | :--- |
| `0x00E1B030` | `bool __thiscall FUN_00e1b030(void* ctx, void* dstStream, void* srcStream)` | `WriteCompressedStream` — hooked to compress streams `>= 64 KB` with Zstandard (`level 2`, frame magic `0xFD2FB528`). |
| `0x00E1B240` | `bool __thiscall FUN_00e1b240(void* ctx, void* dstStream, void* srcStream)` | `ReadCompressedStream` — peeks first 4 bytes; decompresses via Zstd if `0xFD2FB528`, else falls back to native `zlib`. |
| `0x00DDFF00` | `uint32_t __thiscall FUN_00ddff00(void* stream)` | `GetUncompressedSize` |
| `0x00DDC2B0` | `bool __thiscall FUN_00ddc2b0(void* stream, uint32_t val)` | `StreamWriteUint32` |
| `0x00DDBEF0` | `bool __thiscall FUN_00ddbef0(void* stream, uint32_t* outVal)` | `StreamReadUint32` |

---

## 2. Finance & Dynamic World Progression (`0x0076AD70` & `0x0076B520`)

| Address | Signature | Purpose |
| :--- | :--- | :--- |
| `0x0076B520` | `void __thiscall FUN_0076b520(void* financeMgr, void* msg)` | `FINANCE_MANAGER::receive_message` — triggers annual June 25 (`g_DayOfYear >= 175`) league rep, nation rep, and youth rating rollover. |
| `0x0076AD70` | `void __thiscall FUN_0076ad70(void* financeMgr, void* paymentPtr)` | `FINANCE_MANAGER::ProcessScheduledPayment` — scales TV/prize payouts (`paymentPtr + 0x18` = `CLUB*`) by `(current_rep / baseline_rep)^2` (`0.50x..4.00x`). |

### Scheduled Payment (`paymentPtr`) Offsets

| Offset | Type | Field / Description |
| :--- | :--- | :--- |
| `+0x18` | `CLUB*` | Recipient club pointer |
| Flags | `uint8_t` | Transfer installments & player clauses use `0x0C, 0x0D, 0x0E, 0x20, 0x30` (excluded from TV scaling) |

---

## 3. Competition, Nation & Calendar Globals

| Symbol / Struct | Address / Offset | Type | Description |
| :--- | :--- | :--- | :--- |
| `g_Database` | `0x0183FE98` | `void*` | Global database root (`+0x10` points to active `CLUB*` table) |
| `g_DayOfYear` | `0x0183FFD8` | `int16_t` | Current day of year (`0..364`; `175` = June 25) |
| `g_CurrentYear` | `0x0183FFDA` | `int16_t` | Current calendar year (e.g. `2006`, `2007`) |
| `g_DbInitialized` | `0x0183FFEC` | `uint8_t` | `1` once game database is loaded and active |
| `REAL_COMP` -> `COMP` | `outerDiv + 0xA0` | `COMP*` | Inner competition struct (`COMP::reputation` at `+0x6C`, i.e. `outerDiv + 0x10C`) |
| `REAL_COMP::division_level` | `outerDiv + 0xE4` | `int8_t` | Tier level (`1` = top flight) |
| `NATION::reputation` | `nation + 0x0E` | `int16_t` | Nation reputation (`1..10000`) |
| `NATION::youth_rating` | `nation + 0x14` | `int16_t` | Nation youth rating (`1..200`, scaled `15..195` dynamically) |
