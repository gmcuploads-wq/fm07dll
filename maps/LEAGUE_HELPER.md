# FM 2007 (7.0.2) Playable Lower Leagues Architecture (`LeagueHelper`)

## Overview

`LeagueHelper` unlocks unplayable lower-tier regional divisions in Football Manager 2007 (`fmpatched.exe` v7.0.2, image base `0x00400000`) at runtime without modifying `server_db.dat`:

* **Switzerland (Tier 3):** Swiss First League (`1. Liga`, parent UID `0x24734` — Groups 1, 2, and 3: `0x575B24`–`0x575B26`, 16 clubs per group; `10 / 18 / 16+16+16` across Tiers 1–3).
* **Germany (Tier 4):** German Oberliga (`0x84C2F4` — 7 active regional divisions: Nordrhein `0x84C062`, Nord `0x84C061`, Westfalen `0x84C063`, Hessen `0x84C068`, Südwest `0x84C067`, Baden-Württemberg `0x84C066`, Bayern `0x84C065`; inactive legacy DB UIDs `0x84C064`, `0x84C069`, `0x84C06A`, `0x84F90A` are skipped; `18 / 18 / 18+18 / 7 Oberligen` across Tiers 1–4).

---

## Core Engine Mechanics (`0x00400000` Base)

### 1. Nation Settings & Division Bounds

* **`AddPlayableComp` (`0x00C3A060`)**: Registers a parent competition container into `NationSettings + 0x28` during `*_get_settings()`:
  * Switzerland (`0x00D0FA70`): `AddPlayableComp(settings, 0x24734, /*tier=*/2, /*flags=*/2)`
  * Germany (`0x00D5DDC0`): `AddPlayableComp(settings, 0x84C2F4, /*tier=*/3, /*flags=*/2)`
* **`*_get_minimum_division_teams`**: Vanilla unplayable divisions pass `max_teams = -1` (`0xFF`) and/or a non-zero inactive pool parent UID (`0x31E` for Switzerland), causing New Game validation (`0x00C3A890`) to skip them.
  * **Switzerland (`0x00D0FBE0`)**: Patched `max_teams` `0xFF -> 0xFE` (`-2`), `min_teams` `0x08 -> 0x10` (`16`), and `parent_uid` `0x31E -> 0x00000000` at offsets `0x00D0FC16`, `0x00D0FC2F`, and `0x00D0FC48`.
  * **Germany (`0x00D5DEC0`)**: Patched `max_teams` `0xFF -> 0x16` (`22`, keeping `min_teams = 10`) across the 8 Oberliga blocks starting at `0x00D5DF16` (stride `0x16`).

### 2. Parent Container vs. Child Sub-Competitions (`SUB_COMP`)

* Parent containers (`0x24734` and `0x84C2F4`) inherit from `COMP` (`0x00C2A4A0`) and store their child group pointers in an array at struct offset **`+0x1C4`** (`void** groups` at `+0x1C8`, `uint8_t count` at `+0x1CC`).
* Child groups (`FUN_00d10190` / `FUN_00d5e850`) inherit from `SUB_COMP` (`0x00DCB220`), whose vtables end at `+0x2C0` (omitting `COMP` slots `+0x2C4`/`+0x2C8`).
* Setting `offset +0xB0 = -1` (`0xFFFF`) on the parent container causes `FUN_00c3e710` to invoke `[vtable + 0x2BC]` (`FUN_00c287e0`) -> **`[vtable + 0x138]`** (`__thiscall void fn(void* thisPtr, uint32_t flag)`), where our custom `*_InitTeams` hooks iterate over `+0x1C8` and initialize each active group.

### 3. Scoped Stage Construction & Promotion/Relegation Balancing

* **Scoped Vtable `BuildStageDef` Wrappers (`[vtable + 0x140]`)**:
  * Child group vtables originally point `+0x140` to `0x00EB3990` (stub returning `NULL`), causing a null dereference in `FUN_00c79690` when building `LEAGUE_STAGE`.
  * Patching `+0x140` (`0x0139C464` for Swiss 1. Liga, `0x013B76FC` for German Oberliga) to `Hooked_SwiGroupBuildStageDef` / `Hooked_GerGroupBuildStageDef` sets thread-local flags (`g_BuildingSwiGroupStage` / `g_BuildingGerGroupStage`) **strictly around the tier-above `BuildStageDef` call** (`0x00D109D0` / `0x00D60400`) without detours on `0x00D60400` itself (which is shared with Regionalliga `0x013B7A2C`).
  * **Bottom-Tier Table Shading Cleanup (`stageDef + 0x14`)**: `0x00D60400` explicitly writes `(numTeams - 14)` to `stageDef + 0x14` *after* `AddRelegRule` returns; the wrappers zero `stageDef + 0x14` on return so no `"R"` shading appears on unlocked Tier 3 / Tier 4 tables.
* **Heap Expansion for German Groups**: `0x00D60400` writes a relegation counter at `thisPtr + 0x1D8` (`param_1 + 0x76`). `Hooked_CompAlloc` (`0x00B862D0`) expands `0x1D8`-byte allocations to `0x1E0` bytes during `Hooked_GerOberligaCtor` to prevent heap corruption.
* **Promotion & Relegation Balancing (`0x00C7C1F0`, `0x00C7C250`, `0x00C7C2A0`)**:
  * **`AddPromoRule` (`0x00C7C1F0`)**: Redirects 1st-place promotion to Swiss Challenge League (`0x21AA1 -> 0x21AA2`, 1 spot per group = 3 total) or German Regionalliga (`0x17 [2. Bundesliga] -> 0x23E0D`, 1 spot per division = 7 total).
  * **`AddRelegRule` (`0x00C7C250`)**:
    * Suppresses circular relegation back into `0x24734`/`0x84C2F4` when building unlocked lowest tiers.
    * **Switzerland Equilibrium (3 up / 3 down)**: Increases Swiss Challenge League (`0x21AA2 -> 0x24734`) relegation from `2` to `3` spots (and updates `stageDef + 0x14 = 3`) to match the 3 promoted 1. Liga champions.
    * **Germany Equilibrium (7 up / 7 down)**: Balances German Regionalliga (`0x23E0D -> 0x84C2F4`) relegation to **4 from first division (Nord) + 3 from second division (Süd) = 7 spots** (replacing vanilla `numTeams - 14`, which relegated `5 + 4 = 9` in Season 1 and `4 + 4 = 8` thereafter; Season 1 transitions `19+18 = 37` teams into the real-life `18+18 = 36` Regionalliga format for Season 2+).
  * **`AddPlayoffRule` (`0x00C7C2A0`)**: Suppresses inherited promotion playoffs on unlocked bottom tiers.

### 4. Multi-Season Rollover, Newgen Intake & `SUB_COMP` Safety Guards

* **`Safe_ParentCompIsFinished` (`[vtable + 0x248]` on Parent Vtables `0x0139C89C` & `0x013B819C`)**:
  * On the nation season-reset date (`FUN_00c3f670`), the engine calls `FUN_00c3cb90` (`NationCompMgr::are_all_playable_comps_finished`), which iterates over every playable domestic league in the nation and invokes `[vtable + 0x248](1, 0, -1, 1, 1)` (`is_season_finished`).
  * Vanilla parent containers (`0x24734` and `0x84C2F4`) have `numStages == 0` (`+0x94 == 0`) on the parent object because all stages live on their child `SUB_COMP` groups (`+0x1C8`), causing `[vtable + 0x248]` to return `0` forever and blocking `_update_settings` and `FUN_00c3af10` (promotion/relegation swaps + next-season fixture generation).
  * Overriding `+0x248` on `0x0139C654` (`0x0139C89C`) and `0x013B7F54` (`0x013B819C`) delegates `[vtable + 0x248]` across all active child groups (`numStages > 0`, skipping inactive German UIDs `0x84C064`, `0x84C069`, `0x84C06A`, `0x84F90A`), returning `1` once all active groups complete their season.
* **`Safe_SubCompGetRegion1F0` (`[vtable + 0x1F0]` on Parent Vtables `0x0139C844` & `0x013B8144`)**:
  * During youth intake / newgen club selection (`REGENERATION_MANAGER::pick_newgen_club_or_template` at `0x008029F0` / crash at `0x00802D61`), the engine resolves the top-level parent `COMP*` (`FUN_00bd2dc0`) and calls `[vtable + 0x1F0]` (`get_region_or_parent_nation`). Parent containers `0x24734` and `0x84C2F4` leave `+0x1F0` unimplemented (returning code bytes like `0x8B500045` in `EAX`), causing `0x00802D61` to crash on `[EAX + 4]`. Patching `+0x1F0` on `0x0139C654` (`0x0139C844`) and `0x013B7F54` (`0x013B8144`) to return `nullptr` allows `0x008029F0` to take its safe null-region path cleanly.
* **`Safe_CompGetDetailLvl` (`0x00C3B2BC` / `0x00C3B2CC`)**: Parent containers (`0x0139C654`, `0x013B7F54`) lack a `'tmdl'` (team details) interface; intercepts `FUN_00c1ff10` calls in `FUN_00c3b240` and returns detail level `1`.
* **`Safe_PostInit2C4` (`0x00C3E96C`)**: Guards the `[vtable + 0x2C4]` (`LAB_00c23be0` -> `FUN_00c75ee0`) call at the end of `FUN_00c3e710` so playable `SUB_COMP` groups (`0x0139C324`, `0x013B75BC`) return safely without reading past the end of their vtables.

### 5. Continental Qualification Table Badges (`FUN_00c75ee0`)

* League table badges (`ECC` = bit `0x01`, `EC` = bit `0x02`/`0x08` at `stage + 0x1C + row * 0x50 + 0x42`) are stamped in `FUN_00c75ee0` by checking each club's active continental competition pointer (`club + 0x54`) for the current season—not by fixed rank slots on Day 1—so clubs competing in Europe appear with `ECC`/`EC` at their current table positions.

---

## Address Reference Table

| Symbol / Hook | Address | Purpose |
| :--- | :--- | :--- |
| `ADDR_COMP_SET_PLAYABLE` | `0x00C1B440` | Marks competition/group playable (`+0xF8 = 1`) |
| `ADDR_COMP_GET_DETAIL_LVL` | `0x00C1FF10` | Queries competition detail level (`'tmdl'`) |
| `ADDR_ADD_PLAYABLE_COMP` | `0x00C3A060` | Adds competition UID & tier to `NationSettings + 0x28` |
| `CALLSITE_DETAIL_LVL_1 / 2` | `0x00C3B2BC`, `0x00C3B2CC` | Rel32 `CALL` sites patched to `Safe_CompGetDetailLvl` |
| `CALLSITE_POST_INIT_2C4` | `0x00C3E96C` | Patched `[vtable + 0x2C4]` call guarded by `Safe_PostInit2C4` |
| `FUN_00c3cb90` / `FUN_00c3f670` | `0x00C3CB90`, `0x00C3F670` | `NationCompMgr` season-end completion check & annual rollover driver |
| `ADDR_STAGE_ADD_PROMO` | `0x00C7C1F0` | Redirects promotion target UID for unlocked tiers (`0x21AA2` / `0x23E0D`) |
| `ADDR_STAGE_ADD_RELEG` | `0x00C7C250` | Suppresses bottom-tier relegation & balances Challenge League (`3`) / Regionalliga (`4+3`) |
| `ADDR_STAGE_ADD_PLAYOFF` | `0x00C7C2A0` | Suppresses inherited promotion playoffs on unlocked tiers |
| `FUN_008029f0` (`0x00802D61`) | `0x008029F0` | Newgen club/template selector calling `[parent_vtable + 0x1F0]` |
| `ADDR_SWI_GET_SETTINGS` | `0x00D0FA70` | Registers `0x24734` (Tier 3) |
| `ADDR_SWI_FIRST_LEAGUE` | `0x00D106E0` | Swiss 1. Liga parent constructor (`vtable 0x0139C654`) |
| `VTABLE_SWI_PARENT_INIT` | `0x0139C78C` | `+0x138` -> `SwiFirstLeague_InitTeams` |
| `VTABLE_SWI_PARENT_1F0` | `0x0139C844` | `+0x1F0` -> `Safe_SubCompGetRegion1F0` (returns `nullptr`) |
| `VTABLE_SWI_PARENT_248` | `0x0139C89C` | `+0x248` -> `Safe_ParentCompIsFinished` (checks active child groups) |
| `VTABLE_SWI_GROUP_STAGEDEF` | `0x0139C464` | `+0x140` -> `Hooked_SwiGroupBuildStageDef` (wraps `0x00D109D0`) |
| `ADDR_GER_GET_SETTINGS` | `0x00D5DDC0` | Registers `0x84C2F4` (Tier 4) |
| `ADDR_GER_OBERLIGA_CTOR` | `0x00D5F3A0` | German Oberliga parent constructor (`vtable 0x013B7F54`) |
| `VTABLE_GER_PARENT_INIT` | `0x013B808C` | `+0x138` -> `GerOberliga_InitTeams` |
| `VTABLE_GER_PARENT_1F0` | `0x013B8144` | `+0x1F0` -> `Safe_SubCompGetRegion1F0` (returns `nullptr`) |
| `VTABLE_GER_GROUP_STAGEDEF` | `0x013B76FC` | `+0x140` -> `Hooked_GerGroupBuildStageDef` (wraps `0x00D60400`) |
| `VTABLE_GER_PARENT_248` | `0x013B819C` | `+0x248` -> `Safe_ParentCompIsFinished` (checks active child groups) |
| `VTABLE_GER_GROUP_STAGEDEF` | `0x013B76FC` | `+0x140` -> `Hooked_GerGroupBuildStageDef` (wraps `0x00D60400`) |
