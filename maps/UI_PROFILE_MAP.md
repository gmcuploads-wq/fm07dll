# UI Profile & Match AI Reverse-Engineering Reference

**Target Binary**: `fm_patched.exe` (x86, Image Base `0x00400000`)

---

## 1. UI Property, Player Profile & Search Filter Offsets (`ShowCAAndPAInProfile`)

### `ACTUAL_PLAYER::get_property` (`0x009D4BB0`)
* **Calling Convention**: `bool __thiscall(int* propObj, uint32_t fourCC, void* outVariant)` (`RET 8`)
* **Object Layout** (`actualPlayer = (uintptr_t)propObj - 0x10`):
  * `+0x00`: `vtable` (`0x0133EC44`)
  * `+0x04`: `vbptr` (`0x0133F1A8`)
  * `+0x14` (`int16_t`): **Current Ability (`CA`)** (`1..200`)
  * `+0x16` (`int16_t`): **Potential Ability (`PA`)** (`-10..-1` or `1..200`)
  * `+0x1C` (`int16_t`): **Weight (kg)**
  * `+0x1E` (`int16_t`): **Height (cm)** (`120..230`)
* **FourCC Property Codes**:
  * `0x50686569` (`'Phei'`): Height (replaced with `CA` in `outVariant` via `VariantSetInt16` at `0x00DF43B0`, `VariantAssign` at `0x00DF1C80`, `VariantDtor` at `0x00DF1C70`)
  * `0x50776569` (`'Pwei'`): Weight (displays `PA` in `fm_patched.exe`)

### Server-Side Profile Serializer (`0x0053C540`) & Client Deserializer (`0x00546760`)
* **`0x0053C540` Signature**: `uint8_t __cdecl(uint32_t param_1, int* person, uint32_t param_3, int param_4, uint32_t param_5)`
  * `person` (`ESI`) is `PERSON*`; calling `PERSON` vtable `+0x284` (`void* __thiscall(void*)`) returns `ACTUAL_PLAYER*`.
  * Captures `{ height, pa, ca }` from `ACTUAL_PLAYER` right before the profile packet is serialized (since `CA` is not transmitted in the vanilla network packet).
* **`0x00546760` Signature**: `void __thiscall(void* panel, int msg)` (`RET 4`)
  * Overwrites `panel + 0x1436` with the captured `CA` when `is_player` (`+0x1364`) is non-zero and `(height, pa)` matches.
* **`PLAYER_PROFILE_PANEL` Layout**:
  * `+0x1364` (`uint8_t`): `is_player` flag (`0` for non-playing staff)
  * `+0x1436` (`int16_t`): Cached **Height** (read by renderer `0x00540B60` at `0x005412B1`: `mov dx, [edi+0x1436]`; replaced with `CA`)
  * `+0x1438` (`int16_t`): Cached **Weight (`PA`)** (read by `0x00540B60` immediately after `+0x1436`)
* **Note on `0x00540B60`**: Compiled with custom LTCG register conventions; hook `0x00546760` (`RET 4`) instead of `0x00540B60` to avoid register clobbering.

### Player Search Filter Dropdowns (`0x008AC540` & `0x008AFC10`)
* **Calling Convention**: `uint32_t __thiscall(void* ruleObj, uint32_t fourCC, void* outVariant)` (`RET 8`)
* **Dropdown Population (`fourCC == 0x69746D73` `'itms'`)**:
  * `0x008AC540` (`'phei'` Height filter rule): Vanilla loop populates `157..198` (`0x9D..0xC6`) via `FormatHeightString` (`0x006808A0`). Hooked in `ui_helper.cpp` to populate `1..200` (step `1`) for `CA` filtering.
  * `0x008AFC10` (`'pwei'` Weight filter rule): Vanilla loop populates `60..100` (`0x3C..0x64`, step `4`) via `FormatWeightString` (`0x00699740`). Hooked in `ui_helper.cpp` to populate `1..200` (step `1`) for `PA` filtering.
  * Filter predicate evaluators (`0x008AC460` / `0x008AFB40`) read `'fmnv'` / `'fmxv'` bounds and query `ACTUAL_PLAYER::get_property` (`0x009D4BB0`) with `'Phei'` / `'Pwei'`, automatically matching against live `CA` and `PA`.

### Display Label & Unit Format Strings (`.rdata`)
* `0x0133BB4C`: `"Height[COMMENT - label for showing a player's height]"` -> patched in-place to `"CA[COMMENT - label for showing a player's height]"` (resolved by `GetPropertyDisplayName` at `0x00B61820` for filter dropdowns, filter rule summaries, and squad/search headers)
* `0x0133AF4C`: `"Weight[COMMENT - label for showing a player's weight]"` -> patched in-place to `"PA[COMMENT - label for showing a player's weight]"`
* `0x012BDBBC`: `"<%number#1> cm[COMMENT - height of a player in centimetres]"` -> patched in-place to `"<%number#1>[COMMENT - height of a player in centimetres]"`
* `0x012C3FE4`: `"<%number#1> kg[COMMENT - weight of a player in kgs]"` -> patched in-place to `"<%number#1>[COMMENT - weight of a player in kgs]"`

---

## 2. Calibrated 2D Match-Engine Constants (`0x00AB60D0` — `EvalPassOptions`)

* **Signature**: `bool __thiscall(void* player, int* outBestPass, uint8_t flags)` (`RET 8`)
* **Pitch Coordinate Scale** (`~10.85` units per meter):
  * `X` (`player + 0x44`): `0 .. 760` (`goalCenterX` at `player + 0x80`, typically `325..380`)
  * `Y` (`player + 0x48`): `0 .. 1139` (`goalY = 0` when `*(int8_t*)(player + 0x57) == 0`, else `*(int*)(player + 0x78)`)
* **`outBestPass` Struct Offsets (`int32_t[]`)**:
  * `[0x00]`: Open-play `actionId` (`0x64` = ground pass, `0x68` = through ball, `0x69` = cross)
  * `[0x01]`: Target `X`
  * `[0x02]`: Target `Y`
  * `[0x0C]`: Evaluated `passScore`
  * `[0x0E]`: Target `matchPlayer*`
* **Match-Player Attribute Scale & Squad Array**:
  * Attributes (`+0xF48` Long Shots, `+0xF54` Heading, `+0xF58` Passing, `+0xF60` Creativity, `+0xF64` Decisions, `+0xF78` Off The Ball, `+0xF7C` Teamwork, `+0xF94` Jumping, `+0xFA4` Strength) use the **`0..100`** internal match scale (`58 ≈ 12/20`).
  * Tactical sliders (`+0x1014` Long Shots) use **`1..20`**.
  * Active match squad array is at `clubPtr + 0x53C` (count at `clubPtr + 0x701`, `int8_t`), with on-pitch check `*(int8_t*)(tmAddr + 0xAD4) == 1`. Do **not** read `matchTeamPtr + 0x5DC` (contains stale heap pointers).
