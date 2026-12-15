# FM 2007 Engine Overhaul (`dsound.dll` Proxy)

A lightweight 32-bit (`x86`) `dsound.dll` proxy plugin for **Football Manager 2007** (`fm.exe`, base `0x00400000`) built with **MinHook** and **Zstandard (`zstd`)**. Designed to modernize save/load performance and add dynamic long-term world progression without altering `.fm` save-file compatibility.

---

## Features

### 1. Multi-Threaded Zstandard Save Compression (`0x00E1B030` & `0x00E1B240`)
* **Fast Save/Load Times:** Replaces FM 2007's legacy single-threaded `zlib` stream compressor (`FUN_00e1b030`) with Zstandard (`level 2`) for streams `>= 64 KB`.
* **100% Backward Compatible:** Automatically inspects the 4-byte frame magic (`0xFD2FB528`) during decompression (`FUN_00e1b240`) and seamlessly falls back to FM 2007's native `zlib` decompressor for older `.fm` saves.

### 2. Dynamic League Reputation & Continental Surge Bonus (`0x0076B520`)
* **Annual Season Rollover:** Runs once per season on **June 25** (`dayOfYear >= 175`, starting in `2007`) via `FINANCE_MANAGER::receive_message`.
* **Club-Driven Prestige:** Evaluates active domestic leagues (`6..32` clubs), weighting top-6 clubs (`3.5x`) alongside overall league depth (`1.0x`) with a `+1350` top-flight prestige offset (`+850` for lower divisions) and a smooth `5%` annual adjustment toward equilibrium.
* **Continental Overachievement Bonus:** Tracks year-over-year reputation changes across each league's top-6 clubs and awards up to `+150` extra reputation points per season when top clubs surge (`> +20.0` average reputation gain from deep continental runs).
* **Clean Diagnostics:** Writes a clean summary of each rollover to `fm07_reputation.log` in the `fm.exe` folder (overwritten each season to avoid file bloat).

### 3. Dynamic Nation Reputation & Youth Rating (`NATION + 0x0E` / `+0x14`)
* **Organic Golden Generations:** Resolves each top-flight league's majority `NATION*` (`outerClub + 0x120`) and adjusts `NATION::reputation` (`+0x0E`) by `10%` of the gap toward the league's new prestige.
* **Directional Youth Scaling:** Shifts `NATION::youth_rating` (`+0x14`, `15..195` scale) gradually by `±1` to `±2` points per season—raising youth rating only when the nation's top flight grows and lowering it only when the top flight declines.
* **Native Save Persistence:** Serialized natively by FM 2007 into `.fm` save files.

### 4. Dynamic TV & Competition Prize Scaling (`0x0076AD70`)
* **Inflation-Proof Long-Term Saves:** Hooks `FINANCE_MANAGER::ProcessScheduledPayment` (`FUN_0076ad70`, `__thiscall`) and scales pure TV, prize money, and sponsor payouts by `(current_league_rep / baseline_league_rep)^2` (clamped between `0.50x` and `4.00x`).
* **AI & Human Parity:** Applies equally to both AI and human-managed clubs (`paymentPtr + 0x18`) while filtering out transfer installments and player clauses (`flags 0x0C, 0x0D, 0x0E, 0x20, 0x30`).

---

## Verified FM 2007 Memory Map (`0x00400000` Base)

| Symbol / Role | Address / Offset | Notes |
| :--- | :--- | :--- |
| `WriteCompressedStream` | `0x00E1B030` | `FUN_00e1b030` (`SI_CompressorContext`) |
| `ReadCompressedStream` | `0x00E1B240` | `FUN_00e1b240` (Zstd magic check + `zlib` fallback) |
| `GetUncompressedSize` | `0x00DDFF00` | `FUN_00ddff00` |
| `StreamWriteUint32` | `0x00DDC2B0` | `FUN_00ddc2b0` |
| `StreamReadUint32` | `0x00DDBEF0` | `FUN_00ddbef0` |
| `FINANCE_MANAGER::receive_message` | `0x0076B520` | `__thiscall` annual June 25 rollover trigger |
| `FINANCE_MANAGER::ProcessScheduledPayment` | `0x0076AD70` | `__thiscall` scheduled transaction processor (`CLUB*` at `paymentPtr + 0x18`) |
| `CLUB::get_reputation` | `0x00B55D50` | `__thiscall` reads First Team reputation (`team + 0x6C`) |
| `CLUB::get_division` | `vtable[0x60 / 4]` | `__thiscall` returns outer `REAL_COMP*` pointer |
| `CLUB::nation` | `outerClub + 0x120` | `NATION*` pointer on outer `CLUB` (`0x1E4` stride) |
| `g_Database` | `0x0183FE98` | `+0x10` points to active `CLUB*` table |
| `g_DayOfYear` / `g_CurrentYear` | `0x0183FFD8` / `0x0183FFDA` | `int16_t` calendar globals (`175` = June 25) |
| `g_DbInitialized` | `0x0183FFEC` | `uint8_t` (`1` once database is loaded) |
| `REAL_COMP` -> `COMP` | `outerDiv + 0xA0` | `COMP::reputation` at `+0x6C` (`outerDiv + 0x10C`) |
| `REAL_COMP::division_level` | `outerDiv + 0xE4` | `int8_t` (`1` = top flight) |
| `NATION::reputation` / `youth_rating` | `+0x0E` / `+0x14` | `int16_t` (`1..10000` and `1..200`) |

---

## Installation & Usage

1. Build `dsound.dll` as **Win32 (`x86`) Release** linked against **MinHook** and static **libzstd**.
2. Place `dsound.dll` directly into your **Football Manager 2007** installation directory next to `fm.exe` (it forwards audio calls to `C:\Windows\System32\dsound.dll`).
3. Launch the game normally—saves created with the DLL active use Zstandard compression automatically, `fm07_reputation.log` updates every June 25, and `fm07_crash.log` records the latest unhandled exception if a crash ever occurs.

---

## AI Context Prompt (For Future Development)

> **Project Context:** FM 2007 (`fm.exe`, 32-bit x86, base `0x00400000`) `dsound.dll` proxy mod using MinHook + static Zstd.  
> **Source:** `https://github.com/gmcuploads-wq/fm07dll`  
> **Active Hooks:** `0x00E1B030` & `0x00E1B240` (Zstd save compression), `0x0076B520` (June 25 dynamic league reputation, continental surge bonus, nation reputation, and youth rating), and `0x0076AD70` (`__thiscall` dynamic TV/prize money scaling).
