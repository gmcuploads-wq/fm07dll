# FM 2007 Engine Overhaul (`dsound.dll` Proxy)

A lightweight 32-bit (`x86`) `dsound.dll` proxy plugin for **Football Manager 2007** (`fm.exe`, base `0x00400000`) built with **MinHook** and **Zstandard (`zstd`)**. Designed to modernize save/load performance, add dynamic long-term world progression, and improve journalist media interaction quality-of-life without altering `.fm` save-file compatibility.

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

### 5. Journalist Media Helper & Mandatory Response Lock (`0x00DD5BB0` & `0x004EF160`)
* **Positive Rapport Tagging (`[+] `):** Hooks `BuildLocalizedString` (`FUN_00dd5bb0`, `__thiscall`) to match constructive/safe media response templates in `.rdata` (with wildcard `<%person#N`, `<%team#N`, and `<%club#N` token support) and prepends `"[+] "` cleanly via FM 2007's native `SI_StringData::insert` (`0x00DD3DE0`).
* **Unskippable "Must Respond" Lock:** Hooks `GetHumanManager` (`FUN_004ef160`, `__cdecl`) to scan recent inbox items (`0x00727100` / `0x00727110`) for unanswered media news vtables (`0x010A4554`, `0x012E7B4C`, `0x010A45C4`), promoting `newsItem + 0x20` from optional (`-3`/`-4`) to mandatory (`-2` / `0xFFFE`) and engaging `g_HumanManager + 0x10` until answered—preventing accidental `"declined to comment"` timeouts while leaving genuine contract offers untouched.

### 6. Automatic Match Split View & Auto-Kickoff (`0x006E10B0`)

- **Default Split View Layout:** Hooks the human `MATCH_SCREEN` constructor (`FUN_006e10b0`, `__thiscall`, 4 stack args) and sends a zero-cursor background click (`WM_LBUTTONDOWN` / `WM_LBUTTONUP`) to FM 2007's client window (`(47, 420)`) on match load so matches open directly in Split View instead of Overview.
- **One-Shot Auto-Play:** Follows the Split View switch with a single click on the Play button (`(43, 575)`) to start play automatically.
- **Once-Per-Match-Day Lock:** Tracks `(g_CurrentYear << 16) | g_DayOfYear` (`0x0183FFDA` / `0x0183FFD8`) so returning to the match screen from Tactics, Team Talk, or Ratings during the same match never re-triggers the clicks.

### 7. Realistic Newly Promoted Board Expectations (`0x00440000`)
* **Promotion-Aware Target Scaling:** Hooks `CLUB_CONFIDENCE::calc_season_expectations` (`FUN_00440000`, `__thiscall`) to detect newly promoted clubs (`TEAM::last_division` at `+0x5C` vs. `TEAM::current_division` at `+0x54` where the new division has higher reputation at `+0x6C`).
* **Prevents Unrealistic Mid-Table Demands:** Downgrades unrealistic *Safe Mid-Table* (`7`), *Stay Clear of Relegation* (`6`), or *Respectable Position* (`4`) goals on `CLUB_CONFIDENCE + 0x2C` to *Relegation Battle* (`5`) so promoted teams are judged on survival rather than immediate mid-table finishes.
* **Clean Diagnostics:** Logs every promoted club evaluation and adjusted expectation to `fm07_board.log` in the `fm.exe` folder (reset cleanly on game startup).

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
| `BuildLocalizedString` | `0x00DD5BB0` | `FUN_00dd5bb0` (`__thiscall` localized string builder; inner `SI_StringData*` at `+0x08`) |
| `SI_StringData::insert` | `0x00DD3DE0` | `FUN_00dd3de0` (`__thiscall` inner UTF-16LE buffer prepender) |
| `GetHumanManager` | `0x004EF160` | `FUN_004ef160` (`__cdecl` returns `g_HumanManager`; `+0x10` = `Must Respond` lock byte) |
| `INBOX::get_news_count` / `get_news_item` | `0x00727100` / `0x00727110` | `FUN_00727100` / `FUN_00727110` (`__thiscall` inbox accessors) |
| `NEWS_ITEM::state` / `flags` | `+0x20` / `+0x22` | `int16_t` (`-2` = Must Respond, `-3`/`-4` = Optional, `0..9` = answered) & `uint8_t` flags |
| Media `NEWS_ITEM` Vtables | `0x010A4554`, `0x012E7B4C`, `0x010A45C4` | Club, pre/post-match, and national team journalist prompt classes |
| `HumanMatchScreen::ctor` | `0x006E10B0` | `FUN_006e10b0` (`__thiscall`, 4 stack args; human match screen initializer) |
| `MATCH_SCREEN::receive_message` | `0x006E0330` | `FUN_006e0330` (`__thiscall` UI message handler; `'slpv'` = `0x736C7076`) |
| `CLUB_CONFIDENCE::calc_season_expectations` | `0x00440000` | `FUN_00440000` (`__thiscall` annual expectation generator; `+0x1C` = `TEAM*`, `+0x2C` = `0..11` enum, `+0x4A`/`+0x59` = predicted finish) |
| `TEAM::current_division` / `last_division` | `+0x54` / `+0x5C` | `REAL_COMP*` / `COMP*` pointers on First Team struct (`+0x6C` = `int16_t` reputation) |
| `CLUB_CONFIDENCE::relegation_subflag` | `+0xF8` | `uint8_t` (`1` = avoid relegation, `0` = fight bravely against relegation) |

---

## Project Structure

* `dllmain.cpp` — `dsound.dll` export forwarding, unhandled exception crash logger (`fm07_crash.log`), MinHook initialization, Zstandard save compression hooks, dynamic reputation/youth rating rollover, and TV/prize scaling hooks.
* `media_helper.h` / `media_helper.cpp` — Positive media response template matching (`[+] ` prefix injection via `0x00DD5BB0` / `0x00DD3DE0`) and unanswered journalist prompt `Must Respond` lock (`0x004EF160`).
- `match_helper.h` / `match_helper.cpp` — Human `MATCH_SCREEN` constructor hook (`0x006E10B0`) that triggers Split View (`(47, 420)`) and Play (`(43, 575)`) once per match day via window-relative client messages without moving the mouse cursor.
* `board_helper.h` / `board_helper.cpp` — Newly promoted club detection and season board expectation balancer (`0x00440000`) with startup-reset diagnostics (`fm07_board.log`).

---

## Installation & Usage

1. Build `dsound.dll` as **Win32 (`x86`) Release** linked against **MinHook** and static **libzstd**.
2. Place `dsound.dll` directly into your **Football Manager 2007** installation directory next to `fm.exe` (it forwards audio calls to `C:\Windows\System32\dsound.dll`).
3. Launch the game normally—saves created with the DLL active use Zstandard compression automatically, `fm07_reputation.log` updates every June 25, positive media options are marked with `[+]`, unanswered media questions lock `Continue` as `Must Respond`, and `fm07_crash.log` records the latest unhandled exception if a crash ever occurs.

---

## AI Context Prompt (For Future Development)

> **Project Context:** FM 2007 (`fm.exe`, 32-bit x86, base `0x00400000`) `dsound.dll` proxy mod using MinHook + static Zstd.  
> **Source:** `https://github.com/gmcuploads-wq/fm07dll`  
> **Active Hooks:** `0x00E1B030` & `0x00E1B240` (Zstd save compression), `0x0076B520` (June 25 dynamic league reputation, continental surge bonus, nation reputation, and youth rating), `0x0076AD70` (`__thiscall` dynamic TV/prize money scaling), `0x00DD5BB0` (`__thiscall` `[+]` positive media choice tagger via `0x00DD3DE0`), `0x004EF160` (`__cdecl` mandatory `Must Respond` lock for unanswered media items), `0x006E10B0` (`__thiscall` once-per-match-day Split View + Play automation in `match_helper.cpp`), and `0x00440000` (`__thiscall` realistic board expectations for newly promoted clubs in `board_helper.cpp`).
