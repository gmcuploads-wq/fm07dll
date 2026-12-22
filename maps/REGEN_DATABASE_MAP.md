# Regen, Database & Attribute Memory Map

Image Base `0x00400000`

---

## 1. Regen & Database Generation Functions

| Address | Signature | Purpose |
| :--- | :--- | :--- |
| `0x00829990` | `int __thiscall FUN_00829990(void* regenMgr, int club, uint32_t role, void*** filter, uint32_t p5, int* p6)` | Master `REGENERATION_MANAGER::generate_person` entry point; creates `PERSON` (`0x1E4` bytes), `ACTUAL_PLAYER` (`0x6C` bytes), and `ACTUAL_NON_PLAYER` (`0x24` bytes). |
| `0x008238C0` | `void* __fastcall FUN_008238c0(void* actualPlayer)` | `ACTUAL_PLAYER` constructor (`0x6C` bytes). |
| `0x00823990` | `void* __fastcall FUN_00823990(void* nonPlayer)` | `ACTUAL_NON_PLAYER` constructor (`0x24` bytes); initializes coaching/physio attributes (`+0x1C..+0x23`) to `0`. |
| `0x00B742D0` | `uint32_t __thiscall FUN_00b742d0(void* actualPlayer, void* p2, int club, uint32_t role, char p5)` | Rolls initial **Current Ability (`CA`)** at `+0x14` from Potential Ability (`PA`) at `+0x16`. |
| `0x00B73DE0` | `uint32_t __thiscall FUN_00b73de0(void* actualPlayer, int club, char role)` | Resolves negative `PA` (`-10..-1`), rolls final **Potential Ability (`PA`)** at `+0x16`, and ensures `PA >= CA`. |
| `0x00B76AD0` | `void __thiscall FUN_00b76ad0(int* actualPlayer, int p2, uint32_t role, int* club)` | Orchestrates newgen position rolling (`0x00BEA790`) and attribute generation (`0x009DA330`). |
| `0x00BEA790` | `uint32_t __thiscall FUN_00bea790(void* actualPlayer, void* person, char flags)` | Rolls positional ratings (`1..20`) across `ACTUAL_PLAYER + 0x1C .. +0x2A`. |
| `0x009DA330` | `void __cdecl FUN_009da330(void* actualPlayer, int flags)` | Generates `1..20` player attributes from `CA` (`+0x14`) and positional ratings (`+0x1C..+0x2A`). |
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

---

## 3. Canonical `PLAYER` Attribute Offsets (`UndefinedFunction_00c03a50`)

Verified from the attribute name-to-offset resolver at `0x00C03A50`:

| Offset | Attribute Name | Offset | Attribute Name | Offset | Attribute Name |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `+0x19` | Crossing | `+0x2B` | Decisions | `+0x3E` | Stamina |
| `+0x1A` | Dribbling | `+0x2C` | One on Ones (GK) | `+0x3F` | Pace |
| `+0x1B` | Finishing | `+0x2D` | Positioning | `+0x40` | Jumping |
| `+0x1C` | Heading | `+0x2E` | Reflexes (GK) | `+0x41` | Leadership / Influence |
| `+0x1D` | Long Shots | `+0x2F` | First Touch | `+0x42` | Dirtiness |
| `+0x1E` | Marking | `+0x30` | Technique | `+0x43` | Balance |
| `+0x1F` | Off the Ball / Movement | `+0x33` | Flair | `+0x44` | Bravery |
| `+0x20` | Passing | `+0x34` | Corners | `+0x45` | **Consistency** |
| `+0x21` | Penalties | `+0x35` | Teamwork | `+0x46` | Aggression |
| `+0x22` | Tackling | `+0x36` | Work Rate | `+0x47` | Agility |
| `+0x23` | Creativity / Vision | `+0x37` | Long Throws | `+0x48` | **Important Matches** |
| `+0x24` | Handling (GK) | `+0x38` | Eccentricity (GK) | `+0x49` | **Injury Proneness** |
| `+0x25` | Aerial Ability (GK) | `+0x39` | Rushing Out (GK) | `+0x4A` | **Versatility** |
| `+0x26` | Command of Area (GK) | `+0x3A` | Tendency to Punch (GK) | `+0x4B` | **Natural Fitness** |
| `+0x27` | Communication (GK) | `+0x3B` | Acceleration | `+0x4D` | **Composure** |
| `+0x28` | Kicking (GK) | `+0x3C` | Free Kicks | `+0x4E` | **Concentration** |
| `+0x29` | Throwing (GK) | `+0x3D` | Strength | | |
| `+0x2A` | Anticipation | | | | |

---

## 4. `ACTUAL_NON_PLAYER` (`0x24` bytes) & `CLUB` Offsets

### `ACTUAL_NON_PLAYER` (`0x00823990`)

| Offset | Type | Field / Description |
| :--- | :--- | :--- |
| `+0x14` | `int32_t` | Unique person/staff database UID (`DAT_0183ffa4`) |
| `+0x1C`–`+0x23` | `uint8_t[8]` | Staff coaching & physiotherapy attributes (`0..20`, initialized to `0` in vanilla `0x00823990`) |

### `ACTUAL_PLAYER::generate_attributes_from_ca_and_pos` (`0x009DA330`)
* **Signature**: `void __thiscall(void* actualPlayer6C, PERSON* person)`
* **Calling Convention Note**: `ECX` passes the `0x6C`-byte `ACTUAL_PLAYER` attribute block (`+0x1C..+0x6A` = 79 attribute/position bytes), while `[ESP+4]` passes `PERSON*`. Do **not** read `[ESP+4]` as `ACTUAL_PLAYER*`.

### `CLUB` (Outer Struct, `0x1E4` Stride)

| Offset | Type | Field / Description |
| :--- | :--- | :--- |
| `+0x64` | `void*` | Team pointer array (`vtable + 0x2C(0)` returns First Team `TEAM*`) |
| `+0x6C` | `int8_t` | Number of teams owned by club |
| `+0xE0` | `int8_t` | **Youth Academy** flag (`1` = has youth academy, `0` = none) |
| `+0xE1` | `int8_t` | **Youth Facilities** rating (`1..20`) |
| `+0x120` | `NATION*` | Pointer to club's primary `NATION` |
| `vtable[0x60 / 4]` | `REAL_COMP*` | `CLUB::get_division()` — returns First Team's outer `REAL_COMP*` |
