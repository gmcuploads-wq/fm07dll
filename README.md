# FM 2007 Engine Overhaul (`dsound.dll` Proxy)

A 32-bit (`x86`) `dsound.dll` proxy plugin for **Football Manager 2007** (`fmpatched.exe`, base `0x00400000`) built with **MinHook** and static **Zstandard (`zstd`)**. It modernizes save/load speed, adds dynamic world progression, refines match tactical AI and newgen generation, and improves journalist and boardroom quality-of-life while keeping `.fm` saves compatible.

---

## Core Features

1. **Zstandard Save Compression (`0x00E1B030`, `0x00E1B240`)**: Compresses save streams `>= 64 KB` with Zstd (`level 2`, magic `0xFD2FB528`) and falls back to native `zlib` when loading legacy `.fm` files.
2. **Dynamic League Reputation (`0x0076B520`)**: Runs every June 25 (`dayOfYear >= 175`) to adjust division reputation (`5%` annual step) using top-6 club strength (`3.5x`), league depth (`1.0x`), and up to `+150` continental surge bonus, logging to `fm07_reputation.log`.
3. **Dynamic Nation Prestige & Youth Rating**: Adjusts each top-flight nation's reputation (`+0x0E`) by `10%` of the gap toward its top division and shifts `youth_rating` (`+0x14`, `15..195`) by `±1..2` per season.
4. **Dynamic TV & Prize Money (`0x0076AD70`)**: Scales non-transfer scheduled payouts by `(current_rep / baseline_rep)^2` (`0.50x..4.00x`) for both AI and human clubs.
5. **Journalist Media Helper (`0x00DD5BB0`, `0x004EF160`)**: Tags constructive media replies with `[+]` via `SI_StringData::insert` (`0x00DD3DE0`) and promotes unanswered media inbox items (`-2`) so `Continue` locks as `Must Respond`.
6. **Auto Split View & Play (`0x006E10B0`)**: Sends a once-per-match-day client click to switch human matches to Split View (`(47, 420)`) and press Play (`(43, 575)`).
7. **Promoted Board Expectations (`0x00440000`)**: Lowers unrealistic mid-table demands on newly promoted clubs to *Relegation Battle* (`5`), logging changes to `fm07_board.log`.
8. **Match AI, Newgens & Staff Fixes (`0x00A71F70`, `0x00A83FB0`, `0x00AB60D0`, `0x00BEA790`, `0x00B73DE0`, `0x00823990`)**:
   * **Smart Substitutions**: Relaxes AI sub cooldown (`+0xA08`) when outfielders drop below `60%` after 55' or `50%` after 46'.
   * **Adaptive Mentality**: Applies a relative `+2` nudge when trailing by 1 goal after 72' (excluding heavy underdogs) or `-2` when protecting a 1-goal lead after 80'.
   * **Pass, Cross & Shot AI**: Boosts byline cutbacks, redirects crosses to stronger aerial targets, discourages weak long shooters outside the box, and rewards high-vision playmakers for killer through-balls.
   * **Newgen Balance & Academy Scaling**: Converts `28%` of central-only newgens into natural `DL`/`WBL` or `DR`/`WBR` fullbacks before attribute generation, and boosts youth intake `PA` (`+6..+14`, max `185`) when club youth setup rating `>= 75`.
   * **Regen Staff Fix**: Seeds secondary coaching/physio attributes (`+0x1C..+0x23`) to `6..13` instead of `0`.

---

## Configuration (`fm07_fixes.ini`)

Generated automatically next to `fmpatched.exe` on first launch:

```ini
[System]
UseZstdCompression=1

[Economy]
DynamicLeagueRep=1
DynamicTVMoney=1

[Helpers]
MediaHelper=1
AutoSplitViewPlay=1
PromotedBoardFix=1

[MatchAI]
SmartSubstitutions=1
AdaptiveAIMentality=1
BetterCrossTargeting=1
SquarePassPriority=1
LongShotDiscipline=1
ThroughBallVision=1

[Newgens]
NewgenPositionBalance=1
YouthAcademyScaling=1

[BugFixes]
RegenStaffAttributes=1

[Diagnostics]
DebugLogging=0
```

---

## Reverse-Engineering Maps

All verified `fmpatched.exe` (`v7.0.2` based) function addresses, vtables, and struct layouts are maintained in [`maps/INDEX.md`](maps/INDEX.md):

* [`maps/MATCH_ENGINE_MAP.md`](maps/MATCH_ENGINE_MAP.md) — `MATCH`, `MATCH_TEAM`, `AI_MANAGER`, `MATCH_PLAYER`, and pass scoring
* [`maps/REGEN_DATABASE_MAP.md`](maps/REGEN_DATABASE_MAP.md) — `REGENERATION_MANAGER`, `ACTUAL_PLAYER`, `ACTUAL_NON_PLAYER`, `CLUB`, and attribute offsets
* [`maps/ECONOMY_FINANCE_MAP.md`](maps/ECONOMY_FINANCE_MAP.md) — Zstd streams, `FINANCE_MANAGER`, `REAL_COMP`, `NATION`, and calendar globals
* [`maps/UI_MEDIA_BOARD_MAP.md`](maps/UI_MEDIA_BOARD_MAP.md) — `HumanMatchScreen`, `BuildLocalizedString`, `NEWS_ITEM`, and `CLUB_CONFIDENCE`

---

## Repository Layout & Installation

* `dllmain.cpp` — `dsound.dll` proxy exports, crash logger (`fm07_crash.log`), Zstd hooks, and dynamic reputation/TV hooks
* `config.h` / `config.cpp` — `fm07_fixes.ini` generator and loader
* `match_ai.h` / `match_ai.cpp` — Match AI, newgen balance, youth academy scaling, regen staff fix, and `fm07_match_ai.log` telemetry
* `media_helper.h` / `media_helper.cpp` — `[+]` positive reply tagger and `Must Respond` lock
* `match_helper.h` / `match_helper.cpp` — Match Split View and auto-Play automation
* `board_helper.h` / `board_helper.cpp` — Newly promoted club board expectation scaler
* `startup_profiler.h` / `startup_profiler.cpp` — Startup profiling

### Quick Start
1. Build **Win32 (`x86`) Release** (or download the `dsound.dll` artifact from GitHub Actions).
2. Copy `dsound.dll` into your **Football Manager 2007** directory alongside `fmpatched.exe` (proxies audio to `C:\Windows\System32\dsound.dll`).
3. Launch the game; `fm07_fixes.ini` will be created on first run.
