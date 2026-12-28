# FM 2007 (7.0.2) Playable Lower Leagues Architecture (`LeagueHelper`)

## Overview

`LeagueHelper` unlocks unplayable lower-tier regional divisions in Football Manager 2007 (`fm.exe` v7.0.2, image base `0x00400000`) at runtime without modifying `server_db.dat`:

* **Switzerland (Tier 3):** Swiss First League (`1. Liga`, parent UID `0x24734` — Groups 1, 2, and 3: `0x575B24`–`0x575B26`, 16 clubs per group).
* **Germany (Tier 4):** German Oberliga (`0x84C2F4` — 7 active regional divisions: Nordrhein `0x84C062`, Nord `0x84C061`, Westfalen `0x84C063`, Hessen `0x84C068`, Südwest `0x84C067`, Baden-Württemberg `0x84C066`, Bayern `0x84C065`).

---

## Core Engine Mechanics (`0x00400000` Base)

### 1. Nation Settings & Division Bounds

* **`AddPlayableComp` (`0x00C3A060`)**: Registers a parent competition container into the nation's playable league hierarchy during `*_get_settings()`:
  * Switzerland: `AddPlayableComp(settings, 0x24734, /*tier=*/2, /*flags=*/2)`
  * Germany: `AddPlayableComp(settings, 0x84C2F4, /*tier=*/3, /*flags=*/2)`
* **`*_get_minimum_division_teams`**: Vanilla unplayable divisions pass `max_teams = -1` (`0xFF`) and/or a non-zero inactive pool parent UID (`0x31E` for Switzerland), causing New Game validation (`0x00C3A890`) to skip them.
  * **Switzerland (`0x00D0FBE0`)**: Patched `max_teams` `0xFF -> 0xFE` (`-2`), `min_teams` `0x08 -> 0x10` (`16`), and `parent_uid` `0x31E -> 0x00000000` at offsets `0x00D0FC16`, `0x00D0FC2F`, and `0x00D0FC48`.
  * **Germany (`0x00D5DEC0`)**: Patched `max_teams` `0xFF -> 0x16` (`22`, keeping `min_teams = 10`) across the 8 Oberliga blocks starting at `0x00D5DF16` (stride `0x16`).

### 2. Parent Container vs. Child Sub-Competitions (`SUB_COMP`)

* Parent containers (`0x24734` and `0x84C2F4`) inherit from `COMP` (`0x00C2A4A0`) and store their child group pointers in an array at struct offset **`+0x1C4`** (`void** groups` at `+0x1C8`, `uint8_t count` at `+0x1CC`).
* Child groups (`FUN_00d10190` / `FUN_00d5e850`) inherit from `SUB_COMP` (`0x00DCB220`), whose vtables end at `+0x2C0` (omitting `COMP` slots `+0x2C4`/`+0x2C8`).
* Setting `offset +0xB0 = -1` (`0xFFFF`) on the parent container causes `FUN_00c3e710` to invoke `[vtable + 0x2BC]` (`FUN_00c287e0`) -> **`[vtable + 0x138]`** (`__thiscall void fn(void* thisPtr, uint32_t flag)`), where our custom `*_InitTeams` hooks iterate over `+0x1C8` and initialize each active group.

### 3. Stage Construction & Promotion/Relegation Filtering

* **Stage Definition (`[vtable + 0x140]`)**: Child group vtables originally point `+0x140` to `0x00EB3990` (stub returning `NULL`), which causes a null dereference in `FUN_00c79690` when building the `LEAGUE_STAGE`. Patching `+0x140` to the nation's tier-above `BuildStageDef` (`0x00D109D0` for Switzerland, `0x00D60400` for Germany) generates valid 2-round league schedules and season calendars.
* **Heap Expansion for German Groups**: `0x00D60400` writes a relegation counter at `thisPtr + 0x1D8` (`param_1 + 0x76`). `Hooked_CompAlloc` (`0x00B862D0`) expands `0x1D8`-byte allocations to `0x1E0` bytes during `Hooked_GerOberligaCtor` to prevent heap corruption.
* **Promotion/Relegation Hooks**:
  * `ADDR_STAGE_ADD_PROMO` (`0x00C7C1F0`): Redirects 1st-place promotion to Swiss Challenge League (`0x21AA2`) or German Regionalliga (`0x23E0D`).
  * `ADDR_STAGE_ADD_RELEG` (`0x00C7C250`) & `ADDR_STAGE_ADD_PLAYOFF` (`0x00C7C2A0`): Suppresses circular relegation back into `0x24734`/`0x84C2F4` and zeroes `stageDef + 0x14` (relegation spots) for the bottom playable tier.

### 4. Safety Guards for `SUB_COMP` & Parent Detail Levels

* **`Safe_CompGetDetailLvl` (`0x00C3B2BC` / `0x00C3B2CC`)**: Parent containers (`0x0139C654`, `0x013B7F54`) lack a `'tmdl'` (team details) interface; intercepts `FUN_00c1ff10` calls in `FUN_00c3b240` and returns detail level `1`.
* **`Safe_PostInit2C4` (`0x00C3E96C`)**: Guards the `[vtable + 0x2C4]` call at the end of `FUN_00c3e710` so playable `SUB_COMP` groups (`0x0139C324`, `0x013B75BC`) return safely without reading past the end of their vtables.

---

## Address Reference Table

| Symbol / Hook | Address | Purpose |
| :--- | :--- | :--- |
| `ADDR_COMP_SET_PLAYABLE` | `0x00C1B440` | Marks competition/group playable (`+0xF8 = 1`) |
| `ADDR_COMP_GET_DETAIL_LVL` | `0x00C1FF10` | Queries competition detail level (`'tmdl'`) |
| `ADDR_ADD_PLAYABLE_COMP` | `0x00C3A060` | Adds competition UID & tier to nation settings |
| `CALLSITE_DETAIL_LVL_1 / 2` | `0x00C3B2BC`, `0x00C3B2CC` | Rel32 `CALL` sites patched to `Safe_CompGetDetailLvl` |
| `CALLSITE_POST_INIT_2C4` | `0x00C3E96C` | Patched `[vtable + 0x2C4]` call guarded by `Safe_PostInit2C4` |
| `ADDR_STAGE_ADD_PROMO` | `0x00C7C1F0` | Redirects promotion target UID for unlocked tiers |
| `ADDR_STAGE_ADD_RELEG` | `0x00C7C250` | Suppresses circular relegation on lowest playable tier |
| `ADDR_STAGE_ADD_PLAYOFF` | `0x00C7C2A0` | Suppresses inherited promotion playoffs |
| `ADDR_SWI_GET_SETTINGS` | `0x00D0FA70` | Registers `0x24734` (Tier 3) |
| `ADDR_SWI_FIRST_LEAGUE` | `0x00D106E0` | Swiss 1. Liga parent constructor (`vtable 0x0139C654`) |
| `VTABLE_SWI_PARENT_INIT` | `0x0139C78C` | `+0x138` -> `SwiFirstLeague_InitTeams` |
| `VTABLE_SWI_GROUP_STAGEDEF` | `0x0139C464` | `+0x140` -> `0x00D109D0` |
| `ADDR_GER_GET_SETTINGS` | `0x00D5DDC0` | Registers `0x84C2F4` (Tier 4) |
| `ADDR_GER_OBERLIGA_CTOR` | `0x00D5F3A0` | German Oberliga parent constructor (`vtable 0x013B7F54`) |
| `VTABLE_GER_PARENT_INIT` | `0x013B808C` | `+0x138` -> `GerOberliga_InitTeams` |
| `VTABLE_GER_GROUP_STAGEDEF` | `0x013B76FC` | `+0x140` -> `0x00D60400` |
