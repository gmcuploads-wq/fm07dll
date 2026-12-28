# FM 2007 (`fmpatched.exe` base v7.0.2) Reverse Engineering Master Map

* **Binary:** `fmpatched.exe` (32-bit x86 PE, Image Base `0x00400000`, no ASLR)
* **Compiler / ABI:** MSVC 32-bit (`__thiscall` passes `this` in `ECX` with callee stack cleanup; `__fastcall` passes first two `<= 32-bit` args in `ECX`, `EDX`; `__cdecl` uses caller stack cleanup)
* **Proxy DLL:** `dsound.dll` (`gmcuploads-wq/fm07dll`) using MinHook + static Zstandard

---

## Domain Map Files

| Map File | Scope | Key Classes Covered |
| :--- | :--- | :--- |
| [`SAVE_MAP.md`](SAVE_MAP.md) | Save / Load Stream Compression & Bloat Reduction | `SAVE`, `LOAD`, `COMPRESSION`, `GAME` |
| [`MATCH_ENGINE_MAP.md`](MATCH_ENGINE_MAP.md) | Live match simulation, tactics, substitutions, open-play passing/crossing/shooting, replay scrubber | `MATCH`, `MATCH_TEAM`, `AI_MANAGER`, `MATCH_PLAYER` |
| [`REGEN_DATABASE_MAP.md`](REGEN_DATABASE_MAP.md) | Newgen player & staff generation, PA/CA rolling, position weights, attributes, savegame deserialization, club/nation structs | `REGENERATION_MANAGER`, `PERSON`, `ACTUAL_PLAYER`, `ACTUAL_NON_PLAYER`, `CLUB`, `NATION` |
| [`ECONOMY_FINANCE_MAP.md`](ECONOMY_FINANCE_MAP.md) | Save/load compression streams, annual June 25 finance tick, TV/prize scaling, calendar globals | `SI_CompressorContext`, `FINANCE_MANAGER`, `REAL_COMP`, `COMP` |
| [`UI_MEDIA_BOARD_MAP.md`](UI_MEDIA_BOARD_MAP.md) | Match screen UI automation, journalist media responses, inbox locking, season board expectations | `HumanMatchScreen`, `SI_StringData`, `NEWS_ITEM`, `CLUB_CONFIDENCE`, `TRAINING_MANAGER` |
| [`UI_PROFILE_MAP.md`](UI_PROFILE_MAP.md) | Player profile CA/PA display, `ACTUAL_PLAYER` property resolution, label/unit string patches, and 2D match-engine pass evaluation constants | `ACTUAL_PLAYER`, `PLAYER_PROFILE_PANEL`, `MATCH_PLAYER` |
| [`CONTRACTS.md`](CONTRACTS.md) | Hard contract expiry enforcement for staff and managers | `CONTRACT_MANAGER` |
| [`TRAINING_MAP.md`](TRAINING_MAP.md) | Training update tick, training happiness evaluation, concern enums, and UI strings | `TRAINING_MANAGER`, `PERSON`, `PlayerTrainingPanel` |
| [`MANAGER_REPUTATION.md`](MANAGER_REPUTATION.md) | Live manager reputation progression hook (`0x00984F70`), job market closing/selection (`0x00787A40`), LTCG job suitability scoring (`0x009BD970`), `NON_PLAYER` reputation offsets (`+0x08..+0x0C`), and `PERSON_RECORD` trophy counters (`+0x124..+0x125`) | `NON_PLAYER`, `PERSON_RECORD`, `JOB_MANAGER` |
| [`LEAGUE_HELPER_MAP.md`](LEAGUE_HELPER_MAP.md) | Lower-tier league unlocking (Swiss 1. Liga `0x24734` Tier 3, German Oberliga `0x84C2F4` Tier 4), parent/child `SUB_COMP` stage & team initialization, promotion/relegation filtering | `COMP`, `SUB_COMP`, `LEAGUE_STAGE`, `LEAGUE_STAGE_DEF` |

---

## Master Function Address Index (`0x00400000` Base)

| Address | Ghidra Symbol | Calling Convention | Class / Role | Active Hook |
| :--- | :--- | :--- | :--- | :--- |
| `0x00440000` | `FUN_00440000` | `__thiscall` | `CLUB_CONFIDENCE::calc_season_expectations` | `board_helper.cpp` |
| `0x0046D610` | `FUN_0046d610` | `__thiscall` | `GAME::load_game` (extracts `.msa` replay archives to `%TEMP%`) | Reference |
| `0x0046ED40` | `FUN_0046ed40` | `__thiscall` | `GAME::save_game` (38-stage save state machine, `DAT_01623ab4`) | Reference |
| `0x004EF160` | `FUN_004ef160` | `__cdecl` | `GetHumanManager()` | `media_helper.cpp` |
| `0x0053C540` | `FUN_0053c540` | `__cdecl` (5 args) | `SerializePlayerProfile` (server-side profile packet builder) | `ui_helper.cpp` |
| `0x00546760` | `FUN_00546760` | `__thiscall` (1 arg) | `PlayerProfilePanel::DeserializeProfile` (`+0x1436` Height, `+0x1438` PA) | `ui_helper.cpp` |
| `0x0061AA70` | `FUN_0061aa70` | `__thiscall` (9 args) | News / Media UI dialog constructor (`CLUB*`, `PERSON*`) | Reference |
| `0x006E0330` | `FUN_006e0330` | `__thiscall` | `MATCH_SCREEN::receive_message` (`'slpv'` = `0x736C7076`) | Reference |
| `0x006E10B0` | `FUN_006e10b0` | `__thiscall` (4 args) | `HumanMatchScreen::ctor` | `match_helper.cpp` |
| `0x00727100` | `FUN_00727100` | `__thiscall` | `INBOX::get_news_count()` | Called by `media_helper.cpp` |
| `0x00727110` | `FUN_00727110` | `__thiscall` | `INBOX::get_news_item(int index)` | Called by `media_helper.cpp` |
| `0x0074E320` | `FUN_0074e320` | `__thiscall` | `CONTRACT_MANAGER::ReleaseExpiredContract` | Called by `contract_helper.cpp` |
| `0x00755FB0` | `FUN_00755fb0` | `__thiscall` | `CONTRACT_MANAGER::ProcessPersonContract` | `contract_helper.cpp` |
| `0x0076AD70` | `FUN_0076ad70` | `__thiscall` | `FINANCE_MANAGER::ProcessScheduledPayment` | `dllmain.cpp` |
| `0x0076B520` | `FUN_0076b520` | `__thiscall` | `FINANCE_MANAGER::receive_message` (June 25 rollover) | `dllmain.cpp` |
| `0x007F4FD0` | `FUN_007f4fd0` | `__thiscall` | `INBOX::save_news_items` (stage `0x05`, capped at 75 items/inbox) | Reference |
| `0x00819D60` | `FUN_00819d60` | `__thiscall` | Replay / highlight scrubber (`match + 0x5F254`) | Reference |
| `0x0081E990` | `FUN_0081e990` | `__cdecl` | `PERSON::assign_second_nationality(PERSON*)` | Reference |
| `0x0081FD30` | `FUN_0081fd30` | `__cdecl` | `PickCityOfBirth(NATION*, CLUB*)` | Reference |
| `0x00820313` | `FUN_00820310` | `__thiscall` | `REGENERATION_MANAGER::save_game` | Reference |
| `0x00822A10` | `FUN_00822a10` | `__cdecl` | `PERSON::assign_city_of_birth(PERSON*, CLUB*)` | Reference |
| `0x008238C0` | `FUN_008238c0` | `__fastcall` | `ACTUAL_PLAYER::ctor` (`0x6C` bytes) | Reference |
| `0x00823990` | `FUN_00823990` | `__fastcall` | `ACTUAL_NON_PLAYER::ctor` (`0x24` bytes) | `match_ai.cpp` |
| `0x00828110` | `FUN_00828110` | `__cdecl` | `REGENERATION_MANAGER::register_and_assign_person` | Reference |
| `0x008289E0` | `FUN_008289e0` | `__cdecl` | `PERSON::assign_favoured_personnel_and_clubs` | Reference |
| `0x00829990` | `FUN_00829990` | `__thiscall` | `REGENERATION_MANAGER::generate_person` | Reference |
| `0x0082BE10` | `FUN_0082be10` | `__thiscall` | `REGENERATION_MANAGER::load_config_file` | Reference |
| `0x00868820` | `FUN_00868820` | `__cdecl` | `GetTrainingHappinessString(uint8_t concern_id)` (`0x00`–`0x28`) | Reference |
| `0x00869D00` | `FUN_00869d00` | `__cdecl` | `TRAINING_MANAGER::assign_player` | Reference |
| `0x0086BC80` | `FUN_0086bc80` | `__stdcall` (`RET 0x8`) | `TRAINING_MANAGER::evaluate_training_happiness` | `training_helper.cpp` |
| `0x0086D2B0` | `FUN_0086d2b0` | `__thiscall` | `TRAINING_MANAGER::update_player` | Reference |
| `0x008D09B0` | `FUN_008d09b0` | `__fastcall` | `NEWS_ITEM::build_media_packet` (`+0x94` national-team null-ptr guard) | `media_helper.cpp` |
| `0x0093B900` | `FUN_0093b900` | `__thiscall` | `PlayerTrainingPanel::UpdateWidgets` | Reference |
| `0x009BF4F0` | `FUN_009bf4f0` | `__thiscall` | `NON_PLAYER` fourCC UI property resolver (`0x4E70xxxx`) | Reference |
| `0x009D4BB0` | `FUN_009d4bb0` | `__thiscall` (2 args) | `ACTUAL_PLAYER::get_property` (`'Phei'` = `0x50686569` Height -> CA override) | `ui_helper.cpp` |
| `0x009DA330` | `FUN_009da330` | `__thiscall` (`RET 4`) | `ACTUAL_PLAYER::generate_attributes_from_ca_and_pos` (`ECX = ACTUAL_PLAYER*`, `[ESP+4] = PERSON*`) | `match_ai.cpp` |
| `0x00A060D0` | `FUN_00a060d0` | `__fastcall` | `ACTUAL_PLAYER` position/attribute `0x4F`-byte stream reader (`ap + 0x1C .. ap + 0x6B`) | Reference |
| `0x00A65B90` | `FUN_00a65b90` | `__cdecl` | `MATCH_TEAM::swap_player_positions` | Reference |
| `0x00A6B3C0` | `FUN_00a6b3c0` | `__thiscall` | `MATCH_TEAM::evaluate_in_match_adjustments` | Reference |
| `0x00A70CD0` | `FUN_00a70cd0` | `__thiscall` | `MATCH_TEAM::get_formation_name_string` | Reference |
| `0x00A718F0` | `FUN_00a718f0` | `__thiscall` | `MATCH_TEAM::get_goal_difference` | Reference |
| `0x00A71F70` | `FUN_00a71f70` | `__fastcall` | `MATCH_TEAM::update_tactical_instructions` | `match_ai.cpp` |
| `0x00A83FB0` | `FUN_00a83fb0` | `__thiscall` | `AI_MANAGER::evaluate_substitutions` | `match_ai.cpp` |
| `0x00AB60D0` | `FUN_00ab60d0` | `__thiscall` | `MATCH_PLAYER::evaluate_pass_options` | `match_ai.cpp` |
| `0x00B4DE50` | `FUN_00b4de50` | `__thiscall` (1 arg) | `CLUB::GetManager(bool recursiveFallback)` (null-`this` guard) | `contract_helper.cpp` |
| `0x00B55D50` | `FUN_00b55d50` | `__thiscall` | `CLUB::get_reputation()` | Called by `dllmain.cpp` |
| `0x00B582C0` | `FUN_00b582c0` | `__fastcall` | `CLUB::get_youth_setup_rating()` (`1..100`) | Called by `match_ai.cpp` |
| `0x00B58370` | `FUN_00b58370` | `__thiscall` | `CLUB::get_youth_intake_ca_range` | Reference |
| `0x00B61820` | `FUN_00b61820` | `__cdecl` (3 args) | `GetPropertyDisplayName` (`'Phei'` `0x0133BB4C` -> `"CA"`, `'Pwei'` `0x0133AF4C` -> `"PA"`) | Reference |
| `0x00B73DE0` | `FUN_00b73de0` | `__thiscall` | `ACTUAL_PLAYER::roll_potential_ability` | `match_ai.cpp` |
| `0x00B742D0` | `FUN_00b742d0` | `__thiscall` | `ACTUAL_PLAYER::roll_initial_current_ability` | Reference |
| `0x00B74620` | `FUN_00b74620` | `__thiscall` | `PERSON::roll_regen_age_and_birthdate` | Reference |
| `0x00B76AD0` | `FUN_00b76ad0` | `__thiscall` | `ACTUAL_PLAYER::generate_newgen_profile` | Reference |
| `0x00B7D6A0` | `FUN_00b7d6a0` | `__cdecl` | `ResolveNegativePA(int16_t* pa)` (`-10..-1`) | Reference |
| `0x00B7F520` | `FUN_00b7f520` | `__thiscall` (`RET 0x8`) | `PERSON::GetHappinessEntry(uint8_t type, int target_id)` | Called by `training_helper.cpp` |
| `0x00B862D0` | `FUN_00b862d0` | `__cdecl` (1 arg) | `CompAlloc(size_t bytes)` (expands German `SUB_COMP` `0x1D8 -> 0x1E0`) | `league_helper.cpp` |
| `0x00BD0AD0` | `FUN_00bd0ad0` | `__cdecl` | `PERSON::assign_second_nationality_and_languages` | Reference |
| `0x00BEA790` | `FUN_00bea790` | `__thiscall` | `ACTUAL_PLAYER::roll_playing_positions` | Reference |
| `0x00C03A50` | `UndefinedFunction_00c03a50` | `__cdecl` | Player Attribute String-to-Offset Resolver (`0x19..0x4E`, relative to `ap + 0x1C`) | Reference |
| `0x00C06930` | `FUN_00c06930` | `__thiscall` (`RET 4`) | `PLAYER::load_from_stream` (savegame player deserialization & `DR/DL + ST` cleanup) | `match_ai.cpp` |
| `0x00DD3DE0` | `FUN_00dd3de0` | `__thiscall` | `SI_StringData::insert` (UTF-16LE prepender) | Called by `media_helper.cpp` |
| `0x00DD5BB0` | `FUN_00dd5bb0` | `__thiscall` | `BuildLocalizedString` | `media_helper.cpp` |
| `0x00DDBEF0` | `FUN_00ddbef0` | `__thiscall` | `StreamReadUint32` | Called by `save_helper.cpp` |
| `0x00DDC2B0` | `FUN_00ddc2b0` | `__thiscall` | `StreamWriteUint32` | Called by `save_helper.cpp` |
| `0x00DDFF00` | `FUN_00ddff00` | `__thiscall` | `GetUncompressedSize` | Called by `save_helper.cpp` |
| `0x00DE4FB0` | `FUN_00de4fb0` | `__thiscall` (6 args) | `CollectFilesByExtension` (skips `.msa` replays at `0x0046FF67`) | `save_helper.cpp` |
| `0x00E1B030` | `FUN_00e1b030` | `__thiscall` | `WriteCompressedStream` (Zstd replacement) | `save_helper.cpp` |
| `0x00E1B240` | `FUN_00e1b240` | `__thiscall` | `ReadCompressedStream` (Zstd + zlib fallback) | `save_helper.cpp` |
| `0x00C06930` | `FUN_00c06930` | `__thiscall` (`RET 4`) | `PLAYER::load_from_stream` (savegame player deserialization & `DR/DL + ST` cleanup) | `match_ai.cpp` |
| `0x00C1B440` | `FUN_00c1b440` | `__thiscall` (1 arg) | `COMP::SetPlayable(uint8_t playable)` (`+0xF8 = 1`) | Called by `league_helper.cpp` |
| `0x00C1FF10` | `FUN_00c1ff10` | `__thiscall` (2 args) | `COMP::GetDetailLevel(char checkTmdl, char flag)` (guarded at `0x00C3B2BC`/`0x00C3B2CC`) | `league_helper.cpp` |
| `0x00C3A060` | `FUN_00c3a060` | `__thiscall` (3 args) | `NationSettings::AddPlayableComp(uint32_t uid, int tier, int flags)` | Called by `league_helper.cpp` |
| `0x00C3E96C` | `FUN_00c3e710` call-site | `__thiscall` (0 args) | Post-init `[vtable + 0x2C4]` call guarded for `SUB_COMP` groups | `league_helper.cpp` |
| `0x00C7C1F0` | `FUN_00c7c1f0` | `__thiscall` (3 args) | `LEAGUE_STAGE_DEF::AddPromoRule(uint32_t targetUid, int spots, int flags)` | `league_helper.cpp` |
| `0x00C7C250` | `FUN_00c7c250` | `__thiscall` (3 args) | `LEAGUE_STAGE_DEF::AddRelegRule(uint32_t targetUid, int spots, int flags)` | `league_helper.cpp` |
| `0x00C7C2A0` | `FUN_00c7c2a0` | `__thiscall` (2 args) | `LEAGUE_STAGE_DEF::AddPlayoffRule(int pos, void* playoffDef)` | `league_helper.cpp` |
| `0x00D0FA70` | `swi_get_settings` | `__cdecl` | Switzerland nation settings builder (registers `0x24734` Tier 3) | `league_helper.cpp` |
| `0x00D10490` | `FUN_00d10490` | `__thiscall` (1 arg) | Swiss group team loader & `LEAGUE_STAGE` builder | Called by `league_helper.cpp` |
| `0x00D106E0` | `FUN_00d106e0` | `__fastcall` | Swiss First League parent constructor (`0x24734`, vtable `0x0139C654`) | `league_helper.cpp` |
| `0x00D109D0` | `UndefinedFunction_00d109d0` | `__thiscall` (2 args) | Swiss `BuildStageDef` (patched into `0x0139C464` `+0x140`) | `league_helper.cpp` |
| `0x00D5DDC0` | `ger_get_settings` | `__cdecl` | Germany nation settings builder (registers `0x84C2F4` Tier 4) | `league_helper.cpp` |
| `0x00D5EFE0` | `FUN_00d5efe0` | `__fastcall` | German group team loader & `LEAGUE_STAGE` builder | Called by `league_helper.cpp` |
| `0x00D5F3A0` | `FUN_00d5f3a0` | `__fastcall` | German Oberliga parent constructor (`0x84C2F4`, vtable `0x013B7F54`) | `league_helper.cpp` |
| `0x00D60400` | `UndefinedFunction_00d60400` | `__thiscall` (2 args) | German `BuildStageDef` (patched into `0x013B76FC` `+0x140`) | `league_helper.cpp` |
| `0x00DD3DE0` | `FUN_00dd3de0` | `__thiscall` | `SI_StringData::insert` (UTF-16LE prepender) | Called by `media_helper.cpp` |
| `0x00DD5BB0` | `FUN_00dd5bb0` | `__thiscall` | `BuildLocalizedString` | `media_helper.cpp` |
| `0x00DDBEF0` | `FUN_00ddbef0` | `__thiscall` | `StreamReadUint32` | Called by `save_helper.cpp` |
| `0x00DDC2B0` | `FUN_00ddc2b0` | `__thiscall` | `StreamWriteUint32` | Called by `save_helper.cpp` |
| `0x00DDFF00` | `FUN_00ddff00` | `__thiscall` | `GetUncompressedSize` | Called by `save_helper.cpp` |
| `0x00DE4FB0` | `FUN_00de4fb0` | `__thiscall` (6 args) | `CollectFilesByExtension` (skips `.msa` replays at `0x0046FF67`) | `save_helper.cpp` |
| `0x00E1B030` | `FUN_00e1b030` | `__thiscall` | `WriteCompressedStream` (Zstd replacement) | `save_helper.cpp` |
| `0x00E1B240` | `FUN_00e1b240` | `__thiscall` | `ReadCompressedStream` (Zstd + zlib fallback) | `save_helper.cpp` |
