# FM 2007 (7.0.2) Reverse Engineering Map Index

Master index of reverse-engineered functions, memory layouts, and active hooks for Football Manager 2007 (`fmpatched.exe` v7.0.2, image base `0x00400000`).

---

## Map Files

* **`maps/LEAGUE_HELPER_MAP.md`**: Playable lower leagues (`LeagueHelper`) — Swiss 1. Liga (`0x24734`) & German Oberliga (`0x84C2F4`), vtable overrides (`+0x138`, `+0x140`, `+0x1F0`, `+0x248`), promotion/relegation balancing, and multi-season rollover mechanics.
* **`maps/SAVE_MAP.md`**: Save serialization & crash guards (`SaveHelper` — `0x00B0FD30`, `0x00B23E60`).
* **`maps/REPUTATION_MAP.md`**: Manager & club reputation mechanics (`ManagerReputation`).
* **`maps/REGEN_DATABASE_MAP.md`**: Newgen / youth intake generation & database layouts (`0x008029F0`).

---

## Master Function Address Index (`0x00400000` Base)

| Address | Ghidra Symbol | Calling Convention | Class / Role | Active Hook / Module |
| :--- | :--- | :--- | :--- | :--- |
| `0x008029F0` | `FUN_008029f0` | `__thiscall` (2 args) | `REGENERATION_MANAGER::pick_newgen_club_or_template` (calls `[parent_vtable + 0x1F0]`) | `league_helper.cpp` (`+0x1F0`) |
| `0x00B0FD30` | `FUN_00b0fd30` | `__stdcall` (2 args) | `SerializeDbObjectRef` (validates DB object pointer & vtable before writing UID) | `save_helper.cpp` |
| `0x00B23E60` | `FUN_00b23e60` | `__thiscall` (3 args) | `SerializeCompRef` (validates `COMP*` / `SUB_COMP*` pointer before `[vtable + 0x1E0]` call) | `save_helper.cpp` |
| `0x00B862D0` | `FUN_00b862d0` | `__cdecl` (1 arg) | `CompAlloc` (heap allocator; expanded `0x1D8 -> 0x1E0` for German Oberliga groups) | `league_helper.cpp` |
| `0x00C1B440` | `FUN_00c1b440` | `__thiscall` (1 arg) | `COMP::set_playable` (`+0xF8 = 1`) | `league_helper.cpp` |
| `0x00C1DC10` | `FUN_00c1dc10` | `__fastcall` (0 args) | `COMP::process_season_end_contracts` | Reference |
| `0x00C1FF10` | `FUN_00c1ff10` | `__thiscall` (2 args) | `COMP::get_detail_level` (`'tmdl'`; guarded at `0x00C3B2BC` & `0x00C3B2CC`) | `league_helper.cpp` |
| `0x00C23920` | `FUN_00c23920` | `__fastcall` (0 args) | `COMP::reset_stages` (`[vtable + 0x2B8]`) | Reference |
| `0x00C287E0` | `FUN_00c287e0` | `__thiscall` (1 arg) | `COMP::init_season` (`[vtable + 0x2BC]`, invokes `[vtable + 0x138]`) | Reference |
| `0x00C2A4A0` | `FUN_00c2a4a0` | `__thiscall` (3 args) | `COMP::COMP` (base competition constructor) | Reference |
| `0x00C3A060` | `FUN_00c3a060` | `__thiscall` (3 args) | `NationSettings::add_playable_comp(uid, tier, flags)` | `league_helper.cpp` |
| `0x00C3AF10` | `FUN_00c3af10` | `__thiscall` (4 args) | `NationCompMgr::reset_and_schedule_comp` (resets competition & generates next season fixtures) | Reference |
| `0x00C3B240` | `FUN_00c3b240` | `__thiscall` (1 arg) | `NationSettings::resolve_detail_levels` (patched calls at `0x00C3B2BC`, `0x00C3B2CC`) | `league_helper.cpp` |
| `0x00C3B9A0` | `FUN_00c3b9a0` | `__thiscall` (1 arg) | `NationSettings::get_fixture_rule(tier)` (`tier < *(char*)(settings + 0x4C)`) | Reference |
| `0x00C3CB90` | `FUN_00c3cb90` | `__thiscall` (2 args) | `NationCompMgr::are_all_playable_comps_finished` (calls `[vtable + 0x248]` on domestic leagues) | `league_helper.cpp` (`+0x248`) |
| `0x00C3E1F0` | `FUN_00c3e1f0` | `__fastcall` (0 args) | `NationCompMgr::init_fixture_rules` | Reference |
| `0x00C3E710` | `FUN_00c3e710` | `__fastcall` (0 args) | `NationCompMgr::init_all_comps` (patched `[vtable + 0x2C4]` call at `0x00C3E96C`) | `league_helper.cpp` |
| `0x00C3F350` | `FUN_00c3f350` | `__fastcall` (0 args) | `NationCompMgr::build_season_summary` | Reference |
| `0x00C3F670` | `FUN_00c3f670` | `__fastcall` (0 args) | `NationCompMgr::on_date_tick` (daily update & annual season rollover trigger) | Reference |
| `0x00C522E0` | `FUN_00c522e0` | `__fastcall` (0 args) | `COMP_MANAGER::process_promotions_and_relegations` | Reference |
| `0x00C75EE0` | `FUN_00c75ee0` | `__fastcall` (0 args) | `LEAGUE_STAGE::update_table_status_flags` (stamps `ECC`/`EC` badges at `row * 0x50 + 0x42`) | Reference |
| `0x00C7C1F0` | `FUN_00c7c1f0` | `__thiscall` (3 args) | `LEAGUE_STAGE_DEF::add_promo_rule(targetUid, spots, flags)` | `league_helper.cpp` |
| `0x00C7C250` | `FUN_00c7c250` | `__thiscall` (3 args) | `LEAGUE_STAGE_DEF::add_releg_rule(targetUid, spots, flags)` | `league_helper.cpp` |
| `0x00C7C2A0` | `FUN_00c7c2a0` | `__thiscall` (2 args) | `LEAGUE_STAGE_DEF::add_playoff_rule(pos, playoffDef)` | `league_helper.cpp` |
| `0x00C89090` | `FUN_00c89090` | `__thiscall` (1 arg) | `COMP_MANAGER::schedule_comp_rollover_events` | Reference |
| `0x00C97EF0` | `FUN_00c97ef0` | `__thiscall` (2 args) | `FIXTURE_SCHEDULER::enqueue_league_fixtures` | Reference |
| `0x00D0FA70` | `swi_get_settings` | `__cdecl` (0 args) | Switzerland `NationSettings` builder (registers `0x24734` Tier 3) | `league_helper.cpp` |
| `0x00D0FBE0` | `swi_get_minimum_division_teams` | `__cdecl` (1 arg) | Switzerland division team bounds (`0x00D0FC16..0x00D0FC4C` patched) | `league_helper.cpp` |
| `0x00D10490` | `FUN_00d10490` | `__thiscall` (1 arg) | Swiss 1. Liga group team & stage loader | `league_helper.cpp` |
| `0x00D106E0` | `FUN_00d106e0` | `__fastcall` (0 args) | Swiss 1. Liga parent container (`0x24734`) constructor (`vtable 0x0139C654`) | `league_helper.cpp` |
| `0x00D109D0` | `FUN_00d109d0` | `__thiscall` (2 args) | Swiss Challenge League / 1. Liga `BuildStageDef` | `league_helper.cpp` |
| `0x00D5DDC0` | `ger_get_settings` | `__cdecl` (0 args) | Germany `NationSettings` builder (registers `0x84C2F4` Tier 4) | `league_helper.cpp` |
| `0x00D5DEC0` | `ger_get_minimum_division_teams` | `__cdecl` (1 arg) | Germany division team bounds (`0x00D5DF16..0x00D5DFB0` patched) | `league_helper.cpp` |
| `0x00D5EFE0` | `FUN_00d5efe0` | `__fastcall` (0 args) | German Oberliga group team & stage loader | `league_helper.cpp` |
| `0x00D5F3A0` | `FUN_00d5f3a0` | `__fastcall` (0 args) | German Oberliga parent container (`0x84C2F4`) constructor (`vtable 0x013B7F54`) | `league_helper.cpp` |
| `0x00D60160` | `FUN_00d60160` | `__thiscall` (2 args) | 1. Bundesliga (`0x16`) `BuildStageDef` (18 teams, 3 relegated to `0x17`) | Reference |
| `0x00D60400` | `FUN_00d60400` | `__thiscall` (2 args) | Regionalliga (`0x23E0D`) & Oberliga group `BuildStageDef` | `league_helper.cpp` |
| `0x00D60660` | `FUN_00d60660` | `__thiscall` (2 args) | 2. Bundesliga (`0x17`) `BuildStageDef` (18 teams, 3 promoted to `0x16`, 4 relegated to `0x23E0D`) | Reference |

---

## Patched Vtable Slots (`LeagueHelper`)

| Vtable Address | Slot Offset | Target Address | Original Function | Hooked Function |
| :--- | :--- | :--- | :--- | :--- |
| `0x0139C654` (Swiss 1. Liga Parent) | `+0x138` | `0x0139C78C` | `0x00C97020` (stub) | `SwiFirstLeague_InitTeams` |
| `0x0139C654` (Swiss 1. Liga Parent) | `+0x1F0` | `0x0139C844` | Unimplemented | `Safe_SubCompGetRegion1F0` (`return nullptr`) |
| `0x0139C654` (Swiss 1. Liga Parent) | `+0x248` | `0x0139C89C` | `COMP::is_season_finished` | `Safe_ParentCompIsFinished` |
| `0x0139C324` (Swiss 1. Liga Group) | `+0x140` | `0x0139C464` | `0x00EB3990` (`return 0`) | `Hooked_SwiGroupBuildStageDef` |
| `0x013B7F54` (German Oberliga Parent) | `+0x138` | `0x013B808C` | `0x00C97020` (stub) | `GerOberliga_InitTeams` |
| `0x013B7F54` (German Oberliga Parent) | `+0x1F0` | `0x013B8144` | Unimplemented | `Safe_SubCompGetRegion1F0` (`return nullptr`) |
| `0x013B7F54` (German Oberliga Parent) | `+0x248` | `0x013B819C` | `COMP::is_season_finished` | `Safe_ParentCompIsFinished` |
| `0x013B75BC` (German Oberliga Group) | `+0x140` | `0x013B76FC` | `0x00EB3990` (`return 0`) | `Hooked_GerGroupBuildStageDef` |
