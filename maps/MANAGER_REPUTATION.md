Image Base `0x00400000`

## Overview
Reverse-engineered the FM 2007 manager reputation, job vacancy, and candidate suitability scoring pipeline to fix the asymmetric evaluation where unemployed human managers are penalized (`CA == 0` and `WorldRep` lag) compared to AI managers (`CA * 50` floor).

## Key Functions

### Job Market & Hiring Pipeline
- `0x007875D0` : `bool __cdecl JOB_ADVERT_MANAGER::CreateJobAdvert(void* club, uint8_t role, FMDate* date, char isHuman)`
  - Creates a `0x30`-byte `JOB_ADVERT` object (`0x00729CC0`), sets expiry window based on `CLUB::reputation` (`+0x6C`), registers it (`0x007865C0`), and broadcasts the vacancy news item (`0x008003D0`).
- `0x007883B0` : `int __fastcall JOB_ADVERT_MANAGER::DailyTick(void* this)`
  - Iterates active `JOB_ADVERT` entries; triggers `0x00787A40` when `ExpiryDate` (`+0x24`) matches `CURRENT_DATE` (`0x0183FFD8` / `0x0183FFDA`).
- `0x00787A40` : `int __cdecl JOB_ADVERT::ProcessClosingAndSelectWinner(void* jobAdvert)`
  - Filters candidate pool via `0x00986130` (`score > 6999`), scores and ranks all eligible applicants via `0x009BD970`, sorts the shortlist with `_qsort` (`0x005FE880`), and dispatches offers via `0x005FD2A0`.
- `0x00786970` : `uint8_t __cdecl JOB_ADVERT::OnApplyForJobPacket(void* packet)`
  - Unpacks `'Hhum'` (`HUMAN_NON_PLAYER*`) and `TEAM*` via `__RTDynamicCast` and posts an async `0x0C`-byte job application event (`0x00786700` -> `0x0058E050` -> `0x0075AD50`).

### Reputation & Suitability Scoring
- `0x00986130` : `int __thiscall PERSON::EvaluateJobInterest(void* this, void* targetClub, uint32_t roleFlags, ...)`
  - Evaluates AI candidate willingness to apply (`> 6999` threshold); immediately returns `5000` for human managers (`IsHuman() != 0`) since human applications are user-initiated.
- `0x009BD970` : `int __fastcall PERSON::CalculateJobSuitabilityScore(void* this, void* targetClub, uint32_t roleFlags, void* targetNation)`
  - Computes candidate ranking score (`-10000..10000`) used to sort job applicants and determine board acceptance.
  - **Calling Convention Warning:** Compiled with MSVC LTCG custom register passing (`EBP`/`ESI`/`EDI`); **do not hook directly with standard `__fastcall`**.
  - **Vanilla Behavior:** AI managers (`IsHuman() == 0`) start with `max(ACTUAL_NON_PLAYER::CA * 50, EffectiveReputation)`, whereas human managers (`IsHuman() == 1`) have `CA = 0` and `(personality_sum - 60) / 2 = 0` (all human personality attributes default to `10` in `0x008A1520`). When unemployed (`GetClub() == nullptr`), human managers lose their club reputation anchor and rely strictly on `HomeRep`, `CurrentRep`, and `WorldRep` (`0x00B65990`).
- `0x00984C80` : `void __thiscall NON_PLAYER::SetCurrentReputation(void* this, int16_t value)`
  - Sets `NON_PLAYER::CurrentReputation` (`+0x0A`), applies club-reputation ceiling and `PERSON_RECORD + 0x120 == 100` (`'d'`) milestone rules, and hard-clamps human managers (`IsHuman() != 0`) to `7999` during the first `365` days (`0x16D`) after `GAME_START_DATE` (`0x0183FFE0`).
- `0x00984F70` : `void __thiscall NON_PLAYER::AddCurrentReputation(void* this, int16_t delta)` **[HOOKED]**
  - Standard `__thiscall` (`ECX = nonPlayerPtr`, `[ESP+4] = int16_t delta`). Applies match/competition reputation deltas to `NON_PLAYER::CurrentReputation` (`+0x0A`) with the same `7999` first-year human cap.
  - **Hook (`manager_reputation.cpp`, `g_Config.UnifiedManagerHiring`):**
    1. Lifts the artificial `7999` first-year human cap when a positive gain pushes `CurrentRep` higher.
    2. Applies a career-trophy floor (`4500 + domesticTitles * 450 + continentalTitles * 800`, capped at `9500`) from `PERSON_RECORD` (`+0x124` / `+0x125`) to `CurrentRep` (`+0x0A`) and `HomeRep` (`+0x0C`) so human managers retain their earned standing after leaving a club.
    3. Keeps `WorldReputation` (`+0x08`) at least `80%` of `max(CurrentRep, HomeRep)` for all managers so international reputation scales realistically with domestic and continental success.
- `0x00B65990` : `int __thiscall PERSON::GetEffectiveReputation(void* personBase, void* targetNationOrClub, char param_3)`
  - Returns domestic (`HomeRep`), continental (`CurrentRep`), foreign (`WorldRep`), or averaged reputation depending on relation (`0x00B63CD0`) between the person and target nation/club.
  - **Calling Convention Warning:** Invokes `0x00B63CD0` with custom register expectations (`ESI`); invoke only via `PERSON` virtual-base vtable `+0x58`.
- `0x00B635B0` : `char __cdecl IsManagerRole(uint32_t roleFlags)`
  - Returns non-zero when `roleFlags` represents a managerial post.

### Competition Milestones & Human Manager Creation
- `0x0078F400` : `void __cdecl COMPETITION::AwardTitle(void* comp, char place)`
  - Awards league/cup honours, logs milestones via `0x00810EB0`, updates Hall of Fame (`0x00872850` -> `0x00872640`), and processes promises (`0x00750930` -> `0x00750580`).
- `0x00810EB0` : `void __cdecl PERSON_RECORD_MANAGER::ProcessMilestone(void* personBase, void* comp, uint32_t place)`
  - Updates `PERSON_RECORD` career stats and increments trophy counters (`+0x124` and `+0x125`) when `place == 1`.
- `0x008A1520` : `void __fastcall CreateHumanManagerData(void* humanManager)`
  - Allocates `ACTUAL_PLAYER` (`0x6C` bytes, `0x008238C0`) and `ACTUAL_NON_PLAYER` (`0x24` bytes, `0x00823990`) and initializes human personality attributes (`vtable + 0x22C..0x244`) to `10`.
- `0x00B7D180` : `void* __thiscall HUMAN_MANAGER::ctor(void* this, int allocBase)` (`0x1E4` bytes, primary vtable `0x0133EC44`)

## Struct Offsets & Vtable Slots

### `NON_PLAYER` / `ACTUAL_NON_PLAYER` (Vtable `0x0134865C`)
- `+0x08` (`int16_t`) : `WorldReputation` (`1..10000`, getter `0x00C05F00` at `vtable + 0x14`)
- `+0x0A` (`int16_t`) : `CurrentReputation` (`1..10000`, getter `0x00BB0530` at `vtable + 0x10`)
- `+0x0C` (`int16_t`) : `HomeReputation` (`1..10000`, getter `0x00BB0520` at `vtable + 0x0C`)
- `+0x14` (`int16_t`) : `CurrentAbility` (`CA`, `1..200`; `0` for human managers)
- `+0x16` (`int16_t`) : `PotentialAbility` (`PA`, `1..200`)

### `NON_PLAYER::AddCurrentReputation` (`0x00984F70`)
* **Signature**: `void __thiscall(void* nonPlayerPtr, int16_t delta)` (`RET 4`)
* **Critical Vtable Distinction**:
  * `nonPlayerVtable[0x100 / 4](nonPlayerPtr, 1)` (`GetRecord(1)`) **must** be invoked with `this = nonPlayerPtr` (`NON_PLAYER*`), **not** `personBase`—calling `personVtable[0x100 / 4]` jumps into an unrelated virtual method and causes a `0x000005DA` access violation.
  * `personVtable[0x1E0 / 4](personBase)` (`is_human()`) **is** invoked on the resolved virtual base (`personBase = nonPlayerPtr + vbOffset + 4`).
* **Reputation Offsets (`NON_PLAYER`)**:
  * `+0x08` (`int16_t`): World Reputation (`1..10000`)
  * `+0x0A` (`int16_t`): Current Reputation (`1..10000`, capped at `7999` during first `365` days for humans in vanilla)
  * `+0x0C` (`int16_t`): Home Reputation (`1..10000`)
* **`PERSON_RECORD` Trophy Counters**:
  * `+0x124` (`uint8_t`): Domestic titles won
  * `+0x125` (`uint8_t`): Continental titles won

### `PERSON` (Virtual Base at `person + 4 + *(int32_t*)(*(uintptr_t*)(person + 4) + 4)`)
- `vtable + 0x58`  : `int GetEffectiveReputation(void* targetNationOrClub, char param_3)` (`0x00B65990`)
- `vtable + 0x100` : `PERSON_RECORD* GetRecord(int createIfMissing)`
- `vtable + 0x1E0` : `bool IsHuman()`
- `vtable + 0x284` : `ACTUAL_PLAYER* GetPlayer()`
- `vtable + 0x298` : `HUMAN_MANAGER* GetHumanManager()`
- `vtable + 0x29C` : `ACTUAL_NON_PLAYER* GetNonPlayer()`

### `PERSON_RECORD`
- `+0x124` (`uint8_t`) : Domestic / primary competition titles won count
- `+0x125` (`uint8_t`) : Continental / secondary competition titles won count

### `CLUB`
- `+0x6C` (`int16_t`) : Club Reputation (`1..10000`, read in `0x009BD970`)
