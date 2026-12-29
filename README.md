# FM 2007 Engine & AI Patch (`dsound.dll`)

A modular x86 DirectSound proxy DLL (`dsound.dll`) for **Football Manager 2007 (v7.0.2, `0x00400000` base)** built with **MinHook** and **Zstandard (Zstd)**. It fixes long-standing engine bugs, speeds up saving/loading, upgrades match-engine decision-making, unlocks lower-tier regional divisions, and adds dynamic long-term world progression.

---

## Features

### System & Performance
* **Zstandard Save Compression (`UseZstdCompression`, `CompressionLevel`)**: Compresses `.fm` save files using Zstandard (levels `1..22`, default `3`) for significantly faster saves and smaller file sizes while remaining 100% backward-compatible with vanilla `zlib` saves.
* **Match Replay Bloat Reduction**: Skips packing `.msa` match replay archives during save serialization (`0x00DE4FB0`) to prevent save-file bloat over multi-decade careers.
* **O(1) String Interning Acceleration (`startup_profiler.cpp`)**: Replaces `FUN_00df7a90`'s 8,192-bucket linked-list collision walks with a thread-safe hash lookup table to drastically reduce startup and database load times.
* **Crash & Exception Diagnostics (`dllmain.cpp`)**: Installs a Vectored Exception Handler (`fm07_crash.log`) that logs registers, stack frames, and active hook stages on fatal faults.

### Playable Lower Leagues
* **Swiss First League (`EnableSwissFirstLeague`)**: Unlocks Tier 3 in Switzerland (`1. Liga`, UID `0x24734` — Groups 1, 2, and 3, 16 clubs per group) at New Game creation with full fixtures, squad management, and promotion rules toward the Challenge League (`0x21AA2`).
* **German Oberliga (`EnableGermanOberliga`)**: Unlocks Tier 4 in Germany (`Oberliga`, UID `0x84C2F4` — 7 active regional divisions: Nordrhein, Nord, Westfalen, Hessen, Südwest, Baden-Württemberg, and Bayern) with full club rosters, fixtures, and promotion rules toward the Regionalliga (`0x23E0D`).

### Dynamic Economy & World Progression
* **Dynamic Competition & Nation Reputation (`DynamicLeagueRep`)**: Evaluates club performance every June 25 (`0x0076B520`) to dynamically adjust active division reputations, parent regional leagues, domestic cups/super cups, continental/international tournaments, nation reputations, and nation youth ratings (`fm07_reputation.log`).
* **Dynamic TV & Prize Money Scaling (`DynamicTVMoney`)**: Hooks `CLUB_FINANCE` income ledgers (`0x00B9B2A0` TV Revenue, `0x00B9B2C0` Prize Money, and `0x00B9B2F0` Sponsorships) to scale payouts proportionally (0.50x..4.00x) to how much a club's division reputation has grown or declined since campaign start.

### Match Engine & Tactical AI
* **Freeze AI Tactical Sliders (`FreezeAITactics`)**: Locks AI team tactical sliders (Mentality, Directness, Width, Tempo, Creative Freedom, Time Wasting, Closing Down) to their pre-kickoff values (`0x00A71F70` / `0x00A75E00`) to prevent artificial mid-match rubberbanding.
* **Smart Substitutions (`SmartSubstitutions`)**: Reduces AI substitution cooldown timers (`0x00A83FB0`) between minutes 46 and 88 when outfield players become heavily fatigued (`Condition < 60%` after 55', or `< 50%` after 46').
* **Square Pass & Cutback Priority (`SquarePassPriority`)**: Encourages players near the byline or wide penalty area to cut the ball back to open teammates in central scoring zones instead of shooting from tight angles.
* **Better Cross Targeting (`BetterCrossTargeting`)**: Redirects open-play crosses toward stronger aerial threats (`Heading`, `Jumping`, `Strength`, `Off the Ball`) inside the penalty box while respecting the onside line.
* **Long-Shot Discipline (`LongShotDiscipline`)**: Discourages players with low `Long Shots` (`< 58/100`) from taking speculative shots from 18–35m when a progressive pass into the box is available.
* **Through-Ball Vision (`ThroughBallVision`)**: Rewards high-`Creativity`, `Passing`, and `Decisions` playmakers for threading open-play killer through-balls.
* **Passive Offside Fix (`FixPassiveOffside`)**: Suppresses false offside flags (`0x00A62450`) triggered by non-interfering attackers positioned more than ~9.5m away from the ball or pass destination.

### Newgens, Staff & Contracts
* **Newgen Position Balance & Savegame Hybrid Fix (`NewgenPositionBalance`)**: Intercepts attribute generation (`0x009DA330`) and savegame player loading (`0x00C06930`) to fix vanilla `FUN_00bea790` striker templates that spawn `DR/DL + ST` hybrids, rebalance defending vs. finishing attributes on existing savegame hybrids, and ensure long-term saves produce natural fullbacks and wingbacks (`DL`, `DR`, `WBL`, `WBR`).
* **Youth Academy Scaling (`YouthAcademyScaling`)**: Grants a Potential Ability (`PA`) ceiling bonus (`0x00B73DE0`) to youth intakes at clubs with top-tier youth setups (`>= 75` rating via `0x00B582C0`).
* **Regen Staff Attributes (`RegenStaffAttributes`)**: Seeds uninitialized `0` coaching and judging attributes (`+0x1C..+0x23`) on newly generated staff (`0x00823990`) with realistic starting values (`6..13`).
* **Hard Contract Expiry (`ForceContractExpiryRelease`, `ApplyToHuman`)**: Forces fixed-term staff and manager contracts (`0x00755FB0`) to expire on their end date (`0x0074E320`) rather than rolling over indefinitely, and guards `CLUB::GetManager` (`0x00B4DE50`) against null-pointer crashes.
* **Unified Manager Reputation & Hiring (`UnifiedManagerHiring`)**: Removes the artificial `7999` first-year reputation ceiling on human managers (`0x00984F70`), credits domestic/continental trophy wins from `PERSON_RECORD` (`+0x124`/`+0x125`), and keeps World Reputation (`+0x08`) aligned with domestic/home reputation.

### Quality-of-Life & UI Helpers
* **Media Interaction Helper & Crash Guard (`MediaHelper`)**: Prefixes positive journalist responses with `[+]` (`0x00DD5BB0`), locks unanswered media questions as *Must Respond* (`0x004EF160`), and sanitizes invalid competition pointers on media news packets (`0x008D09B0`) to prevent crashes.
* **Show CA & PA in Profiles (`ShowCAAndPAInProfile`)**: Displays live **Current Ability (CA)** and **Potential Ability (PA)** instead of Height and Weight on player profiles (`0x0053C540` / `0x00546760`) and squad/search tables (`0x009D4BB0`), renames `"Height"` / `"Weight"` labels to `"CA"` / `"PA"` (`0x0133BB4C` / `0x0133AF4C`), and strips `cm` / `kg` unit suffixes (`0x012BDBBC` / `0x012C3FE4`).
* **Promoted Board Expectations Fix (`PromotedBoardFix`)**: Prevents newly promoted clubs and heavy relegation underdogs from being handed unrealistic mid-table board expectations (`0x00440000`).
* **Auto Split View & Play (`AutoSplitViewPlay`)**: Automatically switches human match screens (`0x006E10B0`) to Split View and presses Play once per match day.

### Training
* **Disable Negative Training Effects (`DisableNegativeTrainingEffects`)**: Prevents negative training happiness evaluations (`0x0086BC80`) from applying progression penalties or persisting negative training concerns.
* **Fast Position Training (`FastPositionTraining`, `PositionTrainingMultiplier`, `DisablePositionDecay`)**: Multiplies positive position-familiarity rolls (`0x0086D98A`) inside `TRAINING_MANAGER::update_player` (`0x0086D2B0`) up to rating `20` (Natural) and optionally bypasses position familiarity decay (`0x0086D9D0`) when retraining stops.

---

## Installation

1. Copy the compiled **`dsound.dll`** into your Football Manager 2007 root installation directory (the same folder as `fm.exe`).
2. Launch the game once to automatically generate **`fm07_fixes.ini`** in the game folder.
3. Edit **`fm07_fixes.ini`** to toggle any feature on (`1`) or off (`0`).

---

## Configuration (`fm07_fixes.ini`)

```ini
[System]
; Uses Zstandard compression for new .fm saves while remaining 100% compatible with older zlib saves (1 = on, 0 = off)
UseZstdCompression=1
; Zstandard compression level (1..22, default = 3)
CompressionLevel=3

[Leagues]
; Unlocks Tier 3 in Switzerland (Swiss First League Groups 1-3) as playable on New Game
EnableSwissFirstLeague=1
; Unlocks Tier 4 in Germany (German Oberliga regional divisions) as playable on New Game
EnableGermanOberliga=1

[Economy]
; Dynamically adjusts league, cup, continental competition, and nation reputations plus youth ratings every June 25
DynamicLeagueRep=1
; Scales TV revenue, competition prize money, and sponsorship payouts proportionally to updated division reputation
DynamicTVMoney=1

[Helpers]
; Marks positive journalist responses with [+] and locks unanswered media questions as Must Respond
MediaHelper=1
; Automatically switches human matches to Split View and presses Play once per match day
AutoSplitViewPlay=1
; Prevents unrealistic mid-table board expectations for newly promoted clubs
PromotedBoardFix=1
; Replaces player Height/Weight with CA/PA, renames labels to CA/PA, strips 'cm'/'kg' units, and unlocks 1..200 search filters
ShowCAAndPAInProfile=1

[Training]
; Disables negative training effects and morale/progression penalties
DisableNegativeTrainingEffects=1
; Multiplies positive position-training familiarity rolls per training tick
FastPositionTraining=1
; Number of familiarity gain rolls per training tick (1..20, default = 3)
PositionTrainingMultiplier=3
; Prevents retrained positions from decaying when position training stops
DisablePositionDecay=1

[MatchAI]
; Allows AI managers to react earlier when outfield players become heavily fatigued
SmartSubstitutions=1
; Freezes AI tactical sliders to their pre-kickoff values to prevent mid-match rubberbanding
FreezeAITactics=1
; Redirects open-play crosses toward stronger aerial threats in the box
BetterCrossTargeting=1
; Encourages players at tight byline angles to square/cut back for open teammates instead of shooting
SquarePassPriority=1
; Discourages low-Long-Shots players from blasting speculative shots outside the box when a progressive pass is open
LongShotDiscipline=1
; Rewards high-Creativity/Passing playmakers for attempting open-play through-balls
ThroughBallVision=1
; Suppresses false offside flags on non-interfering attackers more than ~9.5m away from the ball or pass target
FixPassiveOffside=1

[Newgens]
; Rebalances newgen position generation, removes DR/DL + ST hybrids, and cleans up existing saves on load
NewgenPositionBalance=1
; Rewards clubs with upgraded Youth Facilities and Youth Academies (>= 75 rating) with higher youth intake PA ceilings
YouthAcademyScaling=1

[Contracts]
; Forces fixed-term staff and manager contracts to expire on their end date instead of rolling over indefinitely
ForceContractExpiryRelease=1
; Applies hard contract expiry to the human manager as well (1 = yes, 0 = AI only)
ApplyToHuman=1

[BugFixes]
; Prevents newly generated regen staff from spawning with 0 in coaching and judging attributes
RegenStaffAttributes=1
; Evaluates AI and human managers by identical reputation and trophy rules instead of static AI CA floors
UnifiedManagerHiring=1

[Diagnostics]

; Logs per-match AI trigger counts and newgen/regen telemetry to fm07_match_ai.log (1 = on, 0 = off)
DebugLogging=0
```

---

## Building from Source

* **Target Architecture**: Win32 (`x86` 32-bit)
* **Toolchain**: MSVC (Visual Studio 2019/2022)
* **Dependencies** (via `vcpkg` `x86-windows-static`):
  * `minhook`
  * `zstd`

---

## Reverse Engineering Maps

Detailed Ghidra function addresses, calling conventions, and internal struct offsets for `fm.exe` (`0x00400000`) are documented in [`maps/INDEX.md`](maps/INDEX.md).
