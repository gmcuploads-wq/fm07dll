# Regen, Database & Attribute Memory Map

Image Base `0x00400000`

---

## 1. Regen, Database & Serialization Functions

| Address | Signature | Purpose |
| :--- | :--- | :--- |
| `0x00829990` | `int __thiscall FUN_00829990(void* regenMgr, int club, uint32_t role, void*** filter, uint32_t p5, int* p6)` | Master `REGENERATION_MANAGER::generate_person` entry point; creates `PERSON` (`0x1E4` bytes), `ACTUAL_PLAYER` (`0x6C` bytes), and `ACTUAL_NON_PLAYER` (`0x24` bytes). |
| `0x008238C0` | `void* __fastcall FUN_008238c0(void* actualPlayer)` | `ACTUAL_PLAYER` constructor (`0x6C` bytes). |
| `0x00823990` | `void* __fastcall FUN_00823990(void* nonPlayer)` | `ACTUAL_NON_PLAYER` constructor (`0x24` bytes); initializes coaching/physio attributes (`+0x1C..+0x23`) to `0`. |
| `0x00B742D0` | `uint32_t __thiscall FUN_00b742d0(void* actualPlayer, void* p2, int club, uint32_t role, char p5)` | Rolls initial **Current Ability (`CA`)** at `+0x14` from Potential Ability (`PA`) at `+0x16`. |
| `0x00B73DE0` | `uint32_t __thiscall FUN_00b73de0(void* actualPlayer, int club, char role)` | Resolves negative `PA` (`-10..-1`), rolls final **Potential Ability (`PA`)** at `+0x16`, and ensures `PA >= CA`. |
| `0x00B76AD0` | `void __thiscall FUN_00b76ad0(int* actualPlayer, int p2, uint32_t role, int* club)` | Orchestrates newgen position rolling (`0x00BEA790`) and attribute generation (`0x009DA330`). |
| `0x00BEA790` | `uint32_t __thiscall FUN_00bea790(void* actualPlayer, void* person, char flags)` | Rolls positional ratings (`1..20`) across `ACTUAL_PLAYER + 0x1C .. +0x2A`. Note: Striker templates (`iStack_300 < 0x142`) hardcode `ST = 20` alongside `DR = 15..20` (and occasionally `DL = 15..18`). |
| `0x009DA330` | `void __thiscall FUN_009da330(void* actualPlayer, void* person)` | Generates `1..20` player attributes (`1..100` internal scale) across `actualPlayer + 0x1C .. +0x6A` (`0x4F` bytes) from `CA` (`+0x14`) and positional ratings (`+0x1C..+0x2A`). `RET 4`. |
| `0x00A060D0` | `bool __fastcall FUN_00a060d0(void* posAttrBlock, SI_Stream* stream)` | Deserializes `1` trailing byte (`+0x4F`) followed by the `0x4F` (79) position/attribute bytes (`actualPlayer + 0x1C .. +0x6A`). Called by savegame (`0x00C06930`) and `virtual_man.dat` (`0x008A0FD0`) loaders. |
| `0x00C06930` | `bool __thiscall FUN_00c06930(void* player, SI_Stream* stream)` | `PLAYER::load_from_stream` (`RET 4`). Deserializes saved player stats (`+0x08..+0x12`), `CA` (`+0x14`), `PA` (`+0x16`), and invokes `0x00A060D0` for `+0x1C..+0x6B`. Hooked by `NewgenPositionBalance` to clean up existing `DR/DL + ST` hybrids on save load. |
| `0x00B582C0` | `int __fastcall FUN_00b582c0(int club)` | Computes club **Youth Setup Rating (`1..100`)** from `club + 0xE1` (Youth Facilities), `club + 0xE0` (Youth Academy), and `team + 0x6C` (Reputation). |
| `0x00B58370` | `uint32_t __thiscall FUN_00b58370(int* club, char role, int16_t* outMinCA, int16_t* outMaxCA)` | Maps `FUN_00b582c0()` youth setup rating into initial youth intake `CA` bounds. |
| `0x00B55D50` | `int16_t __thiscall FUN_00b55d50(void* club)` | Returns First Team reputation (`team + 0x6C`). |

---

## 2. `ACTUAL_PLAYER` (`0x6C` bytes) Struct Layout

| Offset | Type | Field / Description |
| :--- | :--- | :--- |
| `+0x14` | `int16_t` | **Current Ability (`CA`, `1..200`)** |
| `+0x16` | `int16_t` | **Potential Ability (`PA`, `-10..-1` or `1..200`)** |
| `+0x1C` | `uint8_t` | Position: **GK** (`1..20`) |
| `+0x1D` | `uint8_t` | Position: **SW** (`1..20`) |
| `+0x1E` | `uint8_t` | Position: **DL** (`1..20`) |
| `+0x1F` | `uint8_t` | Position: **DC** (`1..20`) |
| `+0x20` | `uint8_t` | Position: **DR** (`1..20`) |
| `+0x21` | `uint8_t` | Position: **DM** (`1..20`) |
| `+0x22` | `uint8_t` | Position: **ML** (`1..20`) |
| `+0x23` | `uint8_t` | Position: **MC** (`1..20`) |
| `+0x24` | `uint8_t` | Position: **MR** (`1..20`) |
| `+0x25` | `uint8_t` | Position: **AML** (`1..20`) |
| `+0x26` | `uint8_t` | Position: **AMC** (`1..20`) |
| `+0x27` | `uint8_t` | Position: **AMR** (`1..20`) |
| `+0x28` | `uint8_t` | Position: **ST** (`1..20`) |
| `+0x29` | `uint8_t` | Position: **WBL** (`1..20`) |
| `+0x2A` | `uint8_t` | Position: **WBR** (`1..20`) |
| `+0x2B..+0x6A` | `uint8_t[64]` | **Player Attributes** (`1..100` internal scale; `5 * displayed_rating`). Indexed via `actualPlayer + 0x1C + attrIndex`. |

---

## 3. Canonical `PLAYER` Attribute Indices (`0x00C03A50`)

Verified from the attribute name-to-index resolver at `0x00C03A50`. Each index is relative to **`ACTUAL_PLAYER + 0x1C`** (`actualPlayer + 0x1C + index`, spanning `actualPlayer + 0x35` through `actualPlayer + 0x6A`) and stored on a **`1..100` internal scale**:

| Index | Address (`ap + 0x1C + idx`) | Attribute Name | Index | Address (`ap + 0x1C + idx`) | Attribute Name | Index | Address (`ap + 0x1C + idx`) | Attribute Name |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `0x19` | `+0x35` | Crossing | `0x2B` | `+0x47` | Decisions | `0x3E` | `+0x5A` | Stamina |
| `0x1A` | `+0x36` | Dribbling | `0x2C` | `+0x48` | One on Ones (GK) | `0x3F` | `+0x5B` | Pace |
| `0x1B` | `+0x37` | Finishing | `0x2D` | `+0x49` | Positioning | `0x40` | `+0x5C` | Jumping |
| `0x1C` | `+0x38` | Heading | `0x2E` | `+0x4A` | Reflexes (GK) | `0x41` | `+0x5D` | Leadership / Influence |
| `0x1D` | `+0x39` | Long Shots | `0x2F` | `+0x4B` | First Touch | `0x42` | `+0x5E` | Dirtiness |
| `0x1E` | `+0x3A` | Marking | `0x30` | `+0x4C` | Technique | `0x43` | `+0x5F` | Balance |
| `0x1F` | `+0x3B` | Off the Ball / Movement | `0x33` | `+0x4F` | Flair | `0x44` | `+0x60` | Bravery |
| `0x20` | `+0x3C` | Passing | `0x34` | `+0x50` | Corners | `0x45` | `+0x61` | **Consistency** |
| `0x21` | `+0x3D` | Penalties | `0x35` | `+0x51` | Teamwork | `0x46` | `+0x62` | Aggression |
| `0x22` | `+0x3E` | Tackling | `0x36` | `+0x52` | Work Rate | `0x47` | `+0x63` | Agility |
| `0x23` | `+0x3F` | Creativity / Vision | `0x37` | `+0x53` | Long Throws | `0x48` | `+0x64` | **Important Matches** |
| `0x24` | `+0x40` | Handling (GK) | `0x38` | `+0x54` | Eccentricity (GK) | `0x49` | `+0x65` | **Injury Proneness** |
| `0x25` | `+0x41` | Aerial Ability (GK) | `0x39` | `+0x55` | Rushing Out (GK) | `0x4A` | `+0x66` | **Versatility** |
| `0x26` | `+0x42` | Command of Area (GK) | `0x3A` | `+0x56` | Tendency to Punch (GK) | `0x4B` | `+0x67` | **Natural Fitness** |
| `0x27` | `+0x43` | Communication (GK) | `0x3B` | `+0x57` | Acceleration | `0x4D` | `+0x69` | **Composure** |
| `0x28` | `+0x44` | Kicking (GK) | `0x3C` | `+0x58` | Free Kicks | `0x4E` | `+0x6A` | **Concentration** |
| `0x29` | `+0x45` | Throwing (GK) | `0x3D` | `+0x59` | Strength | | | |
| `0x2A` | `+0x46` | Anticipation | | | | | | |

---

## 4. `ACTUAL_NON_PLAYER` (`0x24` bytes) & `CLUB` Offsets

### `ACTUAL_NON_PLAYER` (`0x00823990`)

| Offset | Type | Field / Description |
| :--- | :--- | :--- |
| `+0x14` | `int32_t` | Unique person/staff database UID (`DAT_0183ffa4`) |
| `+0x1C`–`+0x23` | `uint8_t[8]` | Staff coaching & physiotherapy attributes (`0..20`, initialized to `0` in vanilla `0x00823990`) |

### `ACTUAL_PLAYER::generate_attributes_from_ca_and_pos` (`0x009DA330`)
* **Signature**: `void __thiscall(void* actualPlayer, void* person)` (`RET 4`)
* **Calling Convention Note**: `ECX` passes `ACTUAL_PLAYER*` (`0x6C` bytes; `+0x1C..+0x6A` = `0x4F` position/attribute bytes), while `[ESP+4]` passes `PERSON*`. When hooking with a naked prologue, account for `[ESP+4]` (`PERSON*`) above the return address.

### `CLUB` (Outer Struct, `0x1E4` Stride)

| Offset | Type | Field / Description |
| :--- | :--- | :--- |
| `+0x64` | `void*` | Team pointer array (`vtable + 0x2C(0)` returns First Team `TEAM*`) |
| `+0x6C` | `int8_t` | Number of teams owned by club |
| `+0xE0` | `int8_t` | **Youth Academy** flag (`1` = has youth academy, `0` = none) |
| `+0xE1` | `int8_t` | **Youth Facilities** rating (`1..20`) |
| `+0x120` | `NATION*` | Pointer to club's primary `NATION` |
| `vtable[0x60 / 4]` | `REAL_COMP*` | `CLUB::get_division()` — returns First Team's outer `REAL_COMP*` |
