# FM 2007 (v7.0.2) — UI Profile & Match AI Reverse-Engineering Reference

**Target Binary**: `fm_patched.exe` (x86, Image Base `0x00400000`)

---

## 1. UI Property & Player Profile Offsets (`ShowCAAndPAInProfile`)

### `ACTUAL_PLAYER::get_property` (`0x009D4BB0`)
* **Calling Convention**: `bool __thiscall(int* propObj, uint32_t fourCC, void* outVariant)` (`RET 8`)
* **Object Layout** (`actualPlayer = (uintptr_t)propObj - 0x10`):
  * `+0x00`: `vtable`
  * `+0x14` (`int16_t`): **Current Ability (`CA`)** (`1..200`)
  * `+0x16` (`int16_t`): **Potential Ability (`PA`)** (`1..200`)
  * `+0x1E` (`int16_t`): **Height (cm)** (`120..230`)
* **FourCC Property Codes**:
  * `0x50686569` (`'Phei'`): Height (replaced with `CA` in `outVariant` via `VariantSetInt16` at `0x00DF43B0`, `VariantAssign` at `0x00DF1C80`, `VariantDtor` at `0x00DF1C70`)
  * `0x50776569` (`'Pwei'`): Weight (displays `PA` in `fm_patched.exe`)

### Player Profile Packet Deserializer (`0x00546760`) & Renderer (`0x00540B60`)
* **`0x00546760` Signature**: `void __thiscall(void* panel, int msg)` (`RET 4`)
* **`PLAYER_PROFILE_PANEL` Layout**:
  * `+0x1436` (`int16_t`): Cached **Height** (read by `0x00540B60` at `0x005412B1`: `mov dx, [edi+0x1436]`)
  * `+0x1438` (`int16_t`): Cached **Weight (`PA`)** (read by `0x00540B60` immediately after `+0x1436`)
* **Note on `0x00540B60`**: Compiled with custom LTCG register conventions; hook `0x00546760` (`RET 4`) instead of `0x00540B60` to avoid register clobbering.

### Unit Format Strings (`.rdata`)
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
