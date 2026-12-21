# Match Engine & Tactical AI Memory Map (`0x00A00000`–`0x00AEFFFF`)

Image Base `0x00400000`

---

## 1. Key Functions

| Address | Signature | Purpose |
| :--- | :--- | :--- |
| `0x00A71F70` | `void __fastcall FUN_00a71f70(MATCH_TEAM* team)` | Updates live team tactical sliders (`Mentality`, `Tempo`, `Pressing`) during match ticks. |
| `0x00A83FB0` | `void __thiscall FUN_00a83fb0(MATCH_TEAM* this, uint8_t flags)` | AI manager substitution evaluator; checks remaining subs, condition, and cooldown timer (`RET 4`). |
| `0x00AB60D0` | `bool __thiscall FUN_00ab60d0(MATCH_PLAYER* this, int* outBestPass, uint8_t flags)` | Evaluates open-play and set-piece pass/cross/through-ball candidates and writes best action to `outBestPass` (`RET 8`). |
| `0x00A62450` | `MATCH_PLAYER* __thiscall FUN_00a62450(BALL* this, MATCH_TEAM* team, MATCH_PLAYER* passer, MATCH_PLAYER* target, char p5, uintptr_t traj, char p7, uint32_t* outFlags, int* p9)` | Evaluates offside positions and returns the interfering offside `MATCH_PLAYER*` (`RET 0x20`). |
| `0x00A5C340` | `int __thiscall FUN_00a5c340(BALL* this, ...)` | Registers ball claim, touch, or offside event (`0x200`) on `BALL` (`RET 0x28`). |
| `0x00A6B3C0` | `void __thiscall FUN_00a6b3c0(MATCH_TEAM* this, int param)` | Evaluates in-match tactical adjustments, role swaps (`0x00A65B90`), and formation shifts. |
| `0x00A70CD0` | `uint32_t __thiscall FUN_00a70cd0(MATCH_TEAM* this, uint32_t p2, int formationId)` | Resolves formation ID (`0xaca9` = `4-4-2`, `0xa548` = `4-2-3-1`, etc.) to display string. |
| `0x00A718F0` | `int __thiscall FUN_00a718f0(MATCH_TEAM* this)` | Returns current goal difference (`goalsFor - goalsAgainst`). |
| `0x00819D60` | `uint32_t __thiscall FUN_00819d60(void* replayCtrl, int tickOffset, char flag)` | Replay / highlight scrubber seeking to `match + 0x5F254 + tickOffset`. |

---

## 2. `MATCH` Struct Offsets

| Offset | Type | Field / Description |
| :--- | :--- | :--- |
| `+0x5F196` | `uint8_t` | Extra time / special match phase flag |
| `+0x5F1B0` | `int32_t` | Active match state (`-1` = inactive/not started) |
| `+0x5F1E0` | `int32_t` | Base match time scale / tick factor |
| `+0x5F1E4` | `int32_t` | Competition/match type (`3` = friendly / unlimited subs) |
| `+0x5F21C` | `BALL*` | Pointer to active `BALL` instance |
| `+0x5F22C` | `MATCH_TEAM*` | Home `MATCH_TEAM*` pointer |
| `+0x5F230` | `MATCH_TEAM*` | Away `MATCH_TEAM*` pointer |
| `+0x5F250` | `int32_t` | Current match clock in ticks (`240` ticks = `1` match minute) |
| `+0x5F254` | `int32_t` | Elapsed match clock in ticks (`minute = (*(int*)(match + 0x5F254)) / 240`) |
| `+0x5F2C0` | `int32_t` | Next scheduled tactical/event evaluation tick |
| `+0x5F3B4` | `MATCH_PLAYER*` | Player currently involved in stoppage/injury event |
| `+0x5FBA4` | `uint32_t` | Match state bitflags (`(flags >> 3) & 1` = highlight active, `0x1000000` = paused/locked) |
| `+0x5FBAC` | `int32_t` | Current ball X coordinate |
| `+0x5FBB0` | `int32_t` | Current ball Y coordinate |
| `+0x653A0` | `int32_t` | Set-piece / dead-ball state (`0` = live open play, non-zero = set piece) |
| `+0x653A4` | `int32_t` | Sub-phase / stoppage state (`0` = normal open play) |

---

## 3. `MATCH_TEAM` Struct Offsets

| Offset | Type | Field / Description |
| :--- | :--- | :--- |
| `+0x64` | `MATCH*` | Pointer to parent `MATCH` instance |
| `+0x68` | `MATCH_CLUB*` | Pointer to own team's match squad container (`+0x53C` = `MATCH_PLAYER*[18]`, `+0x701` = squad count) |
| `+0x6C` | `MATCH_TEAM*` | Pointer to opponent's `MATCH_TEAM` instance |
| `+0x70` | `int8_t` | Team side index (`0` = home, `1` = away) |
| `+0x718` | `int32_t` | Live defensive / offside line Y coordinate |
| `+0x8F8` | `uint32_t` | Active formation / tactical bitmask |
| `+0x970` | `uint8_t` | Control flags (`(flags & 1) != 0` = human-controlled; `(flags & 3) != 0` = human/assisted) |
| `+0x974` | `int8_t` | Sending-off / red card counter |
| `+0x978` | `int32_t` | Goals scored by this team |
| `+0x97C` | `int32_t` | Goals conceded by this team |
| `+0x984` | `int8_t` | Active injury / forced sub flag |
| `+0x986` | `int8_t` | Live **Mentality** slider (`1..20`) |
| `+0x989` | `int8_t` | Live **Tempo** slider (`1..20`) |
| `+0x98C` | `int8_t` | Live **Closing Down (Pressing)** slider (`1..20`) |
| `+0x9A8` | `int8_t` | Emergency injury substitution pending flag |
| `+0x9E8` | `int32_t` | Cached goal difference (`goalsFor - goalsAgainst`) |
| `+0xA08` | `int32_t` | Match clock tick (`+0x5F250`) when last substitution was made (used by cooldown gate in `0x00A83FB0`) |
| `+0xEB6` | `int8_t` | Backup/shadow **Closing Down** slider (`1..20`, must stay synced with `+0x98C`) |
| `+0xEB7` | `int8_t` | Backup/shadow **Mentality** slider (`1..20`, must stay synced with `+0x986`) |
| `+0xEB8` | `int8_t` | Backup/shadow **Tempo** slider (`1..20`, must stay synced with `+0x989`) |
| `+0xF6C` | `int32_t` | Current formation ID |
| `+0xF8C` | `int8_t` | Remaining substitutions available (`0..3` in competitive matches) |
| `+0xF8D` | `int8_t` | Substitution window active flag |

### `MATCH_CLUB` (`team + 0x68`) Sub-Offsets

| Offset | Type | Field / Description |
| :--- | :--- | :--- |
| `+0xEC` | `int16_t` | Club reputation (`0..10000`) |
| `+0x53C` | `MATCH_PLAYER*[18]` | Full matchday squad array (11 starters + up to 7 subs) |
| `+0x5DC` | `MATCH_PLAYER*[11]` | Active on-pitch 11-player array |
| `+0x638` | `uint8_t` | Active on-pitch player count |
| `+0x701` | `int8_t` | Total matchday squad size (`<= 18`) |
| `+0x704` | `int32_t` | Active outfield/on-pitch player count (`< 11` after red card) |

---

## 4. `MATCH_PLAYER` Struct Offsets

| Offset | Type | Field / Description |
| :--- | :--- | :--- |
| `+0x44` | `int32_t` | Pitch X coordinate (lateral width) |
| `+0x48` | `int32_t` | Pitch Y coordinate (length; `0` = home goal line, `*(int*)(p + 0x78)` = away goal line) |
| `+0x57` | `int8_t` | Attacking direction (`0` = attacking toward `Y = 0`, `1` = attacking toward `Y = *(int*)(p + 0x78)`) |
| `+0x64` | `MATCH*` | Pointer to parent `MATCH` |
| `+0x68` | `MATCH_TEAM*` | Pointer to player's own `MATCH_TEAM` |
| `+0x6C` | `MATCH_TEAM*` | Pointer to opponent's `MATCH_TEAM` |
| `+0x70` | `MATCH_CLUB*` | Pointer to player's own `MATCH_CLUB` (`+0x5DC` = active 11 teammates) |
| `+0x78` | `int32_t` | Pitch max Y length |
| `+0x80` | `int32_t` | Pitch center X coordinate (goal center X) |
| `+0x914` | `int8_t` | Tactical slot index (`0..10`) |
| `+0x972` | `int8_t` | Live physical **Condition** (`0..100`) |
| `+0x982` | `uint16_t` | Role/position bitflags (`0x01` = Goalkeeper, `0x08` = Defender, `0x10/0x20` = Midfielder, `0x40` = Striker) |
| `+0x984` | `uint16_t` | Secondary tactical instruction flags |
| `+0xAD4` | `int8_t` | Pitch status (`1` = active on pitch, `2` = subbed off, `4` = injured on pitch, `5` = red carded, `8` = unused sub on bench) |
| `+0xAD5` | `int8_t` | Injury severity state (`1` or `2` = minor knock/treatable, `3`/`4` = forced off) |
| `+0xADD` | `int8_t` | Player set-piece taker lock (`0` = open play, non-zero = executing set piece) |
| `+0xCD4` | `int32_t` | Computed fitness/suitability score used by `qsort` in `0x00A83FB0` |
| `+0xF48` | `int32_t` | **Long Shots** (`1..100` internal scale) |
| `+0xF54` | `int32_t` | **Heading** (`1..100` internal scale) |
| `+0xF58` | `int32_t` | **Passing** (`1..100` internal scale) |
| `+0xF60` | `int32_t` | **Creativity / Vision** (`1..100` internal scale) |
| `+0xF64` | `int32_t` | **Decisions** (`1..100` internal scale) |
| `+0xF78` | `int32_t` | **Off the Ball / Movement** (`1..100` internal scale) |
| `+0xF7C` | `int32_t` | **Teamwork** (`1..100` internal scale) |
| `+0xF94` | `int32_t` | **Jumping** (`1..100` internal scale) |
| `+0xFA4` | `int32_t` | **Strength** (`1..100` internal scale) |
| `+0x1014` | `int32_t` | Personal tactical **Long Shots** instruction slider (`1..20`) |

---

## 5. `outBestPass` Buffer Layout (`0x00AB60D0`)

| Index (`int32_t[]`) | Byte Offset | Field / Description |
| :--- | :--- | :--- |
| `outBestPass[0x00]` | `+0x00` | **Action ID** (`0x66`/`0x67` = standard/short pass, `0x68` = killer through-ball, `0x69` = open-play cross, `0x6A` = dribble, `0x71` = wide/flank pass, `0x7A` = clearance) |
| `outBestPass[0x01]` | `+0x04` | Target destination X coordinate |
| `outBestPass[0x02]` | `+0x08` | Target destination Y coordinate |
| `outBestPass[0x0C]` | `+0x30` | **Evaluated Action Score** (`<= 0` = no valid option; higher wins over shooting/dribbling) |
| `outBestPass[0x0E]` | `+0x38` | `MATCH_PLAYER*` pointer to target teammate |
