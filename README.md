# FM 2007 Engine Overhaul (`dsound.dll` Proxy)

A lightweight 32-bit (`x86`) `dsound.dll` proxy plugin for **Football Manager 2007** (`fm.exe`, base `0x00400000`) built with **MinHook** and **Zstandard (`zstd`)**. Designed to modernize save/load performance and add dynamic long-term world progression without altering `.fm` save-file compatibility.

---

## Features

### 1. Multi-Threaded Zstandard Save Compression (`0x00E1B030` & `0x00E1B240`)
* **Fast Save/Load Times:** Replaces FM 2007's legacy single-threaded `zlib` stream compressor (`FUN_00e1b030`) with Zstandard (`level 2`) for streams `>= 64 KB`.
* **100% Backward Compatible:** Automatically inspects the 4-byte frame magic (`0xFD2FB528`) during decompression (`FUN_00e1b240`) and seamlessly falls back to FM 2007's native `zlib` decompressor for older `.fm` saves.

### 2. Dynamic League Reputation & UEFA Coefficient Bonus (`0x0076B520`)
* **Annual Season Rollover:** Runs once per season on **June 25** (`dayOfYear >= 175`, starting in `2007`) via `FINANCE_MANAGER::receive_message`.
* **Club-Driven Prestige:** Evaluates active domestic leagues (`6..32` clubs), weighting top-6 clubs (`3.0x`) alongside overall league depth (`1.0x`) with a `+950` top-flight prestige offset and a smooth `5%` annual adjustment toward equilibrium.
* **European Overachievement Bonus:** Awards up to `+150` extra reputation points per season when a league's European participants average `> 6.0` UEFA coefficient points.
* **Clean Diagnostics:** Writes a clean summary of each rollover to `fm07_reputation.log` in the `fm.exe` folder (overwritten each season to avoid file bloat).

### 3. Dynamic Nation Reputation & Youth Rating (`NATION + 0x1C` / `+0x1E`)
* **Organic Golden Generations:** When a nation's top flight (`division_level == 1`) rises or falls, its `NATION::reputation` (`+0x1C`) adjusts by `10%` of the gap and `NATION::youth_rating` (`+0x1E`, `1..200`) shifts gradually by `±1` to `±2` points per season (`15..165` scale).
* **Native Save Persistence:** Serialized natively by FM 2007 into `.fm` save files.

### 4. Dynamic TV & Competition Prize Scaling (`0x0076AD70`)
* **Inflation-Proof Long-Term Saves:** Hooks FM 2007's scheduled financial transaction processor (`FUN_0076ad70`) and scales pure TV, prize money, and sponsor payouts by `(current_league_rep / baseline_league_rep)^2` (clamped between `0.50x` and `4.00x`).
* **AI & Human Parity:** Applies equally to both AI and human-managed clubs while filtering out transfer installments and player clauses (`flags 0x0C, 0x0D, 0x0E, 0x20, 0x30`).

---

## Verified FM 2007 Memory Map (`0x00400000` Base)

| Symbol / Role | Address / Offset | Notes |
| :--- | :--- | :--- |
| `WriteCompressedStream` | `0x00E1B030` | `FUN_00e1b030` (`SI_CompressorContext`) |
| `ReadCompressedStream` | `0x00E1B240` | `FUN_00e1b240` (Zstd magic check + `zlib` fallback) |
| `GetUncompressedSize` | `0x00DDFF00` | `FUN_00ddff00` |
| `StreamWriteUint32` | `0x00DDC2B0` | `FUN_00ddc2b0` |
| `StreamReadUint32` | `0x00DDBEF0` | `FUN_00ddbef0` |
| `FINANCE_MANAGER::receive_message` | `0x0076B520` | Annual June 25 rollover trigger |
| `ProcessScheduledPayment` | `0x0076AD70` | Scheduled club income/expense processor |
| `CLUB::get_reputation` | `0x00B55D50` | Reads First Team reputation (`team + 0x6C`) |
| `CLUB::get_division` | `vtable[0x60 / 4]` | Returns outer `REAL_COMP*` pointer |
| `g_Database` | `0x0183FE98` | `+0x10` points to active `CLUB*` table |
| `g_DayOfYear` / `g_CurrentYear` | `0x0183FFD8` / `0x0183FFDA` | `int16_t` calendar globals (`175` = June 25) |
| `g_DbInitialized` | `0x0183FFEC` | `uint8_t` (`1` once database is loaded) |
| `REAL_COMP` -> `COMP` | `outerDiv + 0xA0` | `COMP::reputation` at `+0x6C` (`outerDiv + 0x10C`) |
| `REAL_COMP::division_level` | `outerDiv + 0xE4` | `int8_t` (`1` = top flight) |
| `NATION::reputation` / `youth_rating` | `+0x1C` / `+0x1E` | `int16_t` (`1..10000` and `1..200`) |

---

## Installation & Usage

1. Build `dsound.dll` as **Win32 (`x86`) Release** linked against **MinHook** and static **libzstd**.
2. Place `dsound.dll` directly into your **Football Manager 2007** installation directory next to `fm.exe` (it forwards audio calls to `C:\Windows\System32\dsound.dll`).
3. Launch the game normally—saves created with the DLL active use Zstandard compression automatically, and `fm07_reputation.log` updates every June 25.

---

## AI Context Prompt (For Future Development)

> **Project Context:** FM 2007 (`fm.exe`, 32-bit x86, base `0x00400000`) `dsound.dll` proxy mod using MinHook + static Zstd.  
> **Source:** `https://github.com/gmcuploads-wq/fm07dll`  
> **Active Hooks:** `0x00E1B030` & `0x00E1B240` (Zstd save compression), `0x0076B520` (June 25 dynamic league reputation, nation reputation, and youth rating), and `0x0076AD70` (dynamic TV/prize money scaling).
