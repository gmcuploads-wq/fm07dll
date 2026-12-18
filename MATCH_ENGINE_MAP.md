# Football Manager 2007 (`fm.exe`) — Match Engine Reverse-Engineering Map

> **Base Address:** `0x00400000` (x86 32-bit, MSVC `__thiscall` / `__fastcall` conventions)  
> **Simulation Cadence:** `8` ticks/second (`480` (`0x1E0`) ticks/minute; `21,600` ticks = 45 min; `43,200` ticks = 90 min; `96,000` ticks = 200 min hard cap)

---

## 1. High-Level Call Architecture

```text
MATCH_SCREEN::receive_message (0x006E0330)
 ├── 'init' (0x696E6974) / 'slpv' (0x736C7076) ──> FUN_006DEEF0(1) [Toggle Split View]
 └── MATCH_CONTROLLER (0x006BFEF0, size 0x2908)
      ├── +0x28D5: Pause flag | FUN_006BB9F0(): Commit Play/Pause state
      └── +0x003C: MATCH* (0x00A2A640, size ~0xAB498)
           └── MATCH::simulate (0x00A23AA0)
                ├── Active Play Tick (0x00A2887C):
                │    ├── FUN_00ADD1A0(): Player physics & movement step
                │    ├── FUN_00A0C650(): Ball trajectory & collision physics
                │    └── MATCH_PLAYER::action (0x00AA41A0): On-pitch player AI & action state machine
                └── Stoppages (0x00A2785E) / Goals / Half-Time:
                     └── MATCH_MANAGER::eval_tactics_subs (0x00A83FB0)
                          ├── MATCH_MANAGER::load_tactics (0x00A75E00) ──> Formation & mentality selection
                          ├── MATCH_MANAGER::assign_positions (0x00A7D740) ──> Pitch slots & instructions (0x00A6F4C0)
                          ├── MATCH_PLAYER::eval_suitability (0x00A4BEC0) ──> Sub-off candidate ranking
                          ├── FUN_00A6FFB0() ──> Bench replacement selection
                          └── MATCH_MANAGER::team_talks (0x00A82580) ──> Pre-match / HT / ET team talks
```

---

## 2. Core Functions & Addresses

| Address | Class / Function Name | Calling Conv | Role & Notes |
| :--- | :--- | :--- | :--- |
| `0x006BFEF0` | `MATCH_CONTROLLER::MATCH_CONTROLLER` | `__thiscall` | Constructor (`size = 0x2908`). Allocates/binds `MATCH*` at `+0x3C`. |
| `0x006BB9F0` | `MATCH_CONTROLLER::commit_pause_state` | `__thiscall` | Commits pause/unpause flag (`+0x28D5`) to playback state (`+0x10`). |
| `0x006C15B0` | `MATCH_CONTROLLER::on_match_tick` | `__thiscall` | Polls match clock & triggers UI/commentary updates. |
| `0x006DEEF0` | `MATCH_SCREEN::set_split_view` | `__thiscall` | `param_1 = 1` activates Split View natively (resolution-independent). |
| `0x006E0330` | `MATCH_SCREEN::receive_message` | `__thiscall` | UI message handler (`'init'` = `0x696E6974`, `'slpv'` = `0x736C7076`). |
| `0x006E10B0` | `MATCH_SCREEN::MATCH_SCREEN` | `__thiscall` | Match screen constructor; stores `MATCH_CONTROLLER*` at `+0x1260`. |
| `0x0084E370` | `load_formation_preset` | `__thiscall` | Loads built-in tactical presets (`1`=4-4-2, `2`=4-2-4, `4`=3-4-3, `9`=4-3-3, `0x21`/`0x22`=4-5-1/5-4-1). |
| `0x00A21790` | `MATCH::init_kickoff` | `__thiscall` | Initializes match state, pitch dimensions, and rating delta table. |
| `0x00A23AA0` | `MATCH::simulate` | `__thiscall` | Master tick simulation loop (`param_2`: `1`=5s slice, `2/3`=1m slice, `8`=full quick-sim). |
| `0x00A2A640` | `MATCH::MATCH` | `__thiscall` | Match engine object constructor (`size = ~0xAB498`). |
| `0x00A39600` | `MATCH_EVENT_HANDLER::log_event` | `__thiscall` | Logs match events (`0x00`=pass, `0x0D`=cross, `0x11`=interception, `0x17`=shot off target, `0x18`=shot on target). |
| `0x00A48AE0` | `MATCH_PLAYER::adjust_rating` | `__thiscall` | Direct rating adjustment helper. |
| `0x00A4BEC0` | `MATCH_PLAYER::eval_suitability` | `__thiscall` | Evaluates positional/fatigue suitability (`evalFlags & 0x4000000` = sub-off ranking). |
| `0x00A4FAA0` | `MATCH_PLAYER::apply_event_rating` | `__thiscall` | Applies match rating delta (`MATCH + 0xAB2C0..0xAB460`) for completed actions. |
| `0x00A59A60` | `MATCH_PLAYER::inflict_injury` | `__thiscall` | Applies match injury/knock and sets injury severity. |
| `0x00A65470` | `MATCH::update_players_tick` | `__thiscall` | Per-tick player stamina/fatigue update (`+0xC0`). |
| `0x00A6F340` | `MATCH_MANAGER::count_attackers` | `__fastcall` | Counts active & bench Strikers (`2`), AMs (`4`), and Wingers (`6`). |
| `0x00A6F4C0` | `MATCH_MANAGER::apply_slot_instructions` | `__thiscall` | Applies individual slot mentality, passing, closing down, forward runs, etc. |
| `0x00A6FFB0` | `select_best_lineup_or_sub` | `__cdecl` | Matches players to formation slots or picks best bench replacement. |
| `0x00A75E00` | `MATCH_MANAGER::load_tactics` | `__fastcall` | Evaluates scoreline/minute urgency (`uStack_14`) and switches formations (`FUN_0084E370`). |
| `0x00A7D740` | `MATCH_MANAGER::assign_positions` | `__fastcall` | Assigns 11 active players to formation slots (`+0x900`), handles GK red-card swaps. |
| `0x00A82580` | `MATCH_MANAGER::team_talks` | `__thiscall` | Executes pre-match, half-time, extra-time, and full-time AI team talks. |
| `0x00A83FB0` | `MATCH_MANAGER::eval_tactics_subs` | `__fastcall` | Master AI manager decision hook (polled ~80–120x/match on stoppages + goals/HT). |
| `0x00AA41A0` | `MATCH_PLAYER::action` | `__fastcall` | Monolithic per-tick player action state machine (`+0xAFC` action ID). |

---

## 3. Data Structures & Key Offsets

### A. `MATCH_SCREEN`

| Offset | Type | Description |
| :--- | :--- | :--- |
| `+0x1260` | `MATCH_CONTROLLER*` | Pointer to active match controller instance. |

### B. `MATCH_CONTROLLER` (`size = 0x2908`)

| Offset | Type | Description |
| :--- | :--- | :--- |
| `+0x0010` | `int` | Playback state (`3` = Playing, `4` = Paused, `5` = Full-Time). |
| `+0x003C` | `MATCH*` | Pointer to underlying `MATCH` simulation object. |
| `+0x28D5` | `uint8_t` | Pause requested flag (`1` = paused, `0` = running; commit via `FUN_006BB9F0`). |

### C. `MATCH` (`size = ~0xAB498`, indexed as `int* param_1` in `0x00A23AA0`)

| Byte Offset | `int` Index | Type | Description |
| :--- | :--- | :--- | :--- |
| `+0x0078` | `[0x1E]` | `int` | Pitch length (`Y` max). |
| `+0x007C` | `[0x1F]` | `int` | Pitch width (`X` max). |
| `+0x0740` | `[0x1D0]` | `MATCH_PLAYER*` | Current player in possession / targeted for pass. |
| `+0x075C` | `[0x1D7]` | `MATCH_PLAYER*` | Current active goalkeeper / ball challenger. |
| `+0x077C` | `[0x1DF]` | `MATCH_PLAYER*` | Last passer / cross deliverer. |
| `+0x0784` | `[0x1E1]` | `MATCH_PLAYER*` | Previous ball possessor. |
| `+0x0788` | `[0x1E2]` | `MATCH_PLAYER*` | Current shooter / last touching attacker. |
| `+0x0794` | `[0x1E5]` | `MATCH_PLAYER*` | Last player to touch the ball (used for throw-in/corner/goal-kick award). |
| `+0x0798` | `[0x1E6]` | `MATCH_PLAYER*` | Designated set-piece taker. |
| `+0x09E8` | `[0x27A]` | `int` | Home team goals scored. |
| `+0x09EC` | `[0x27B]` | `int` | Away team goals scored (also used transiently as foul/last-touch ref). |
| `+0x0B40` | `[0x2D0]` | `char` | Active player count on pitch (up to `22`, pointers at `+0x0A78` / `[0x29E]`). |
| `+0x5F191` | — | `uint8_t` | Match started / clock active flag. |
| `+0x5F194` | — | `uint16_t` | Match engine rules/version flags (`0x218` / `0x219` / `0x223` checks). |
| `+0x5F196` | — | `uint8_t` | Background / quick-sim flag (`1` = non-visual quick-sim). |
| `+0x5F208` | `[0x17C82]` | `int` | Match injury proneness / physical intensity modifier. |
| `+0x5F20C` | `[0x17C83]` | `void*` | Ball trajectory & collision state struct (`+0x3EF4` = goal/out-of-play state). |
| `+0x5F250` | `[0x17C94]` | `int` | Active ball-in-play ticks. |
| `+0x5F254` | `[0x17C95]` | `int` | **Total match clock in ticks** (`8` ticks/sec, `480` ticks/min). |
| `+0x5F268` | `[0x17C9A]` | `int` | Next scheduled simulation event tick. |
| `+0x5F35C` | `[0x17CD7]` | `int` | Current ball flight / shot action type (`0x130`=header, `0x138..0x13B`=shot). |
| `+0x5F3B4` | `[0x17CED]` | `MATCH_PLAYER*` | Currently injured player awaiting treatment/sub. |
| `+0x5FBA4` | `[0x17EE9]` | `uint32_t` | Match state bitflags (`bit 0` = paused/stopped, `bit 9` (`0x200`) = set-piece/stoppage, `bit 10` (`0x400`) = kickoff/goal restart, `bit 17` (`0x20000`) = clock running). |
| `+0x5FBAC` | `[0x17EEB]` | `int` | Ball `X` coordinate (`0..pitchWidth`). |
| `+0x5FBB0` | `[0x17EEC]` | `int` | Ball `Y` coordinate (`0..pitchLength`). |
| `+0x5FBB4` | `[0x17EED]` | `int` | Ball `Z` height / pitch condition modifier. |
| `+0x5FBB8` | `[0x17EEE]` | `int` | Weather / wind / surface friction modifier. |
| `+0x5FBBC` | `[0x17EEF]` | `int` | Set-piece spot `X` coordinate. |
| `+0x5FBC0` | `[0x17EF0]` | `int` | Set-piece spot `Y` coordinate. |
| `+0x6539C` | `[0x194E7]` | `TEAM*` | Team pointer (Home / attacking reference). |
| `+0x653A0` | `[0x194E8]` | `TEAM*` | Team awarded the current set piece. |
| `+0x653A4` | `[0x194E9]` | `int` | Set-piece type (`1`=Corner, `2/3`=Throw-in, `6`=Goal kick, `7/8/11`=Free kick/Penalty). |
| `+0xAB2C0..0xAB460` | — | `int` | **Match Rating Delta Table** (per-event rating bonuses/penalties passed to `FUN_00A4FAA0`). |

### D. `MATCH_MANAGER` (`this` in `0x00A83FB0`, `0x00A75E00`, `0x00A7D740`)

| Byte Offset | `int` Index | Type | Description |
| :--- | :--- | :--- | :--- |
| `+0x0064` | `[0x19]` | `MATCH*` | Back-pointer to parent `MATCH` object. |
| `+0x0068` | `[0x1A]` | `TEAM*` | Managed team pointer (`+0x53C` = squad `MATCH_PLAYER*`, `+0x701` = squad count). |
| `+0x006C` | `[0x1B]` | `TEAM*` | Opponent team pointer. |
| `+0x0074` | `[0x1D]` | `char` | Side index (`0` = Home, `1` = Away). |
| `+0x08E4` | `[0x239]` | `int` | Available Attacking Midfielders (`AM`) count. |
| `+0x08E8` | `[0x23A]` | `int` | Available Strikers (`ST`) count. |
| `+0x08EC` | `[0x23B]` | `int` | Available Wingers (`AMR/AML/MR/ML`) count. |
| `+0x08F8` | `[0x23E]` | `uint32_t` | Primary evaluation flags (`0x8800` standard, `0x4008800` emergency GK). |
| `+0x0900` | `[0x240]` | `short[11]` | Formation slot position bitmasks (`1` = GK). |
| `+0x092E` | — | `short[11]` | Formation slot role/mentality flags. |

| `+0x095C` | `[0x257]` | `uint8_t[11]` | Slot occupied flags (`1` = filled). |
| `+0x0967` | — | `char` | Human-controlled team flag (`0` = AI controlled, `1` = Human). |
| `+0x0969` | — | `char` | Manager's **Preferred Formation ID**. |
| `+0x096A` | — | `char` | Manager's **Attacking Formation ID** (used when chasing a deficit). |
| `+0x096B` | — | `char` | Manager's **Defensive / Contain Formation ID** (used when protecting a lead). |
| `+0x096C` | `[0x25B]` | `char` | Manager's **Second Preferred Formation ID**. |
| `+0x0974` | `[0x25D]` | `char` | Heavy underdog / defensive posture flag. |
| `+0x0978` | `[0x25E]` | `int` | Manager tactical attacking mentality bias. |
| `+0x0984` | `[0x261]` | `char` | Heavy favorite / attacking posture flag. |
| `+0x09D8` | `[0x276]` | `int` | Substitutions used so far (`0..3` in competitive matches). |
| `+0x09DC` | `[0x277]` | `int` | Maximum substitutions allowed (`3` competitive, higher in friendlies). |
| `+0x09E8` | `[0x27A]` | `int` | Current goal difference (`ownGoals - oppGoals`). |
| `+0x0A08` | `[0x282]` | `int` | **Last tactical/substitution evaluation tick** (cooldown reference). |
| `+0x0F6C` | `[0x3DB]` | `int` | Active tactic preset ID. |
| `+0x0F74` | `[0x3DD]` | `char` | Active formation ID. |
| `+0x0F8C` | — | `char` | Remaining substitutions available (`maxSubs - subsUsed`). |

### E. `MATCH_PLAYER` (`this` in `0x00A4BEC0`, `0x00AA41A0`)

| Byte Offset | Type | Description |
| :--- | :--- | :--- |
| `+0x0030` | `int` | Scheduled arrival/completion tick for current movement/action. |
| `+0x0044` | `int` | Current `X` coordinate on pitch. |
| `+0x0048` | `int` | Current `Y` coordinate on pitch. |
| `+0x004C` | `short` | Current facing angle (`0..359` degrees). |
| `+0x0050` | `int` | Player height / jumping reach baseline (`cm`). |
| `+0x0060` | `int` | Current movement speed / momentum. |
| `+0x0064` | `MATCH*` | Pointer to parent `MATCH` (`*(int*)(player + 0x64)`). |
| `+0x0068` | `TEAM*` | Player's own `TEAM*`. |
| `+0x006C` | `TEAM*` | Opponent `TEAM*`. |
| `+0x0074` | `char` | Side index (`0` = Home, `1` = Away). |
| `+0x00BC` | `int` | **Starting match fitness / condition** (`0..10000`, e.g. `9800` = `98.0%`). |
| `+0x00C0` | `int` | **Accumulated match fatigue drain** (`liveCondition% = (BC - C0) / 100`). |
| `+0x0360` | `int` | Decisions attribute (`1..20`). |
| `+0x085C` | `int` | In-match morale / confidence (`0..10000`). |
| `+0x0914` | `char` | Player index in match array (`0..21`). |
| `+0x0915` | `char` | Current assigned formation slot (`0..10`). |
| `+0x0982` | `uint8_t` | Player role flags (`bit 0` (`0x01`) = Goalkeeper). |
| `+0x0AD4` | `char` | Match squad status (`1` = On pitch, `4` = Sent off/injured off, `7` = Subbed off, `8` = On bench). |
| `+0x0AEC` | `int` | Target `X` coordinate for current action/pass/shot. |
| `+0x0AF0` | `int` | Target `Y` coordinate for current action/pass/shot. |
| `+0x0AF4` | `int` | Target `Z` height for current action/pass/shot. |
| `+0x0AF8` | `int` | Ball kick/pass power or speed. |
| `+0x0AFC` | `int` | **Current Player Action State ID** (`0..4`=move, `0xC8..0xD7`=set piece, `0x12C..0x13C`=shot/header, `0x25A`=control, `0x2C3`=pass, `0x322..0x326`=GK save, `0x385..0x387`=tackle). |
| `+0x0C00` | `int` | Next scheduled AI decision tick for this player. |
| `+0x0CC4` | `int` | **Live match rating** (scaled integer; `600`–`1000` -> `6.0`–`10.0`). |
| `+0x105C` | `void*` | Per-match player stats struct (`+0x18`=shots, `+0x19`=shots on target, `+0x45`=passes/tackles attempted, `+0x46`=completed, `+0x47`=key passes, `+0x4B`=crosses). |

---

## 4. Candidate Mod Improvements & Hook Specifications

### Option 1: AI Manager Substitutions & Fatigue Selection (Recommended — Highest Impact / Lowest Risk)
* **Root Cause in Vanilla FM 2007:**
  1. `MATCH_MANAGER::eval_tactics_subs` (`0x00A83FB0`) enforces a cooldown of `(100 - minute) * 120` ticks (`4,800` ticks = **10 full minutes** between sub checks at minute 60) and restricts early 3rd-sub usage, causing AI teams to delay changes until minute 78–85.
  2. `MATCH_PLAYER::eval_suitability` (`0x00A4BEC0`) only applies severe quadratic fatigue penalties when live condition `(+0xBC - +0xC0) / 100` drops below `37.5%` (`3750`), leaving exhausted `60%–66%` starters on the pitch.
* **Hook Design:**
  * **Hook `0x00A83FB0` (`eval_tactics_subs`):** For AI teams (`*(char*)(aiMgr + 0x967) == 0`) with subs remaining (`*(char*)(aiMgr + 0xF8C) > 0`), scan active outfield players (`+0xAD4 == 1`, `(+0x982 & 1) == 0`). If `minute >= 55` and any starter has `liveCondition < 6600` (`66%`) or `matchRating < 580` (`5.8`), cap the cooldown (`aiMgr + 0xA08`) to at most `960` ticks (`2` minutes) so the AI evaluates a substitution on the next stoppage.
  * **Hook `0x00A4BEC0` (`eval_suitability`):** When `(evalFlags & 0x4000000) != 0` (AI sub-off candidate ranking), subtract a progressive fatigue penalty when `liveCondition < 6800` (`68%`) so exhausted players are prioritized for substitution ahead of rested players.

### Option 2: AI Manager Late-Game Tactical Reactivity (High Impact / Low Risk)
* **Root Cause in Vanilla FM 2007:** AI managers rarely re-trigger `load_tactics()` (`0x00A75E00`) in the final 20 minutes unless a goal or red card just occurred.
* **Hook Design:**
  * Inside the `0x00A83FB0` hook, when `minute >= 70` and `abs(goalDiff) == 1` (`*(int*)(aiMgr + 0x9E8)`), periodically set `param_2 |= 4` (every ~5 minutes / `2,400` ticks) so `load_tactics()` (`0x00A75E00`) shifts trailing AI teams to their Attacking Formation (`+0x96A`) and leading AI teams to their Defensive Formation (`+0x96B`).

### Option 3: Resolution-Independent `match_helper.cpp` (High QoL / Zero Risk)
* **Root Cause in Current DLL:** Simulated mouse clicks at hardcoded `(47, 420)` and `(43, 575)` fail on non-default window sizes or custom skins.
* **Hook Design:**
  * Hook `MATCH_SCREEN::receive_message` (`0x006E0330`): on `'init'` (`0x696E6974`), call `FUN_006DEEF0(1)` (`set_split_view(1)`) directly and clear `*(uint8_t*)(matchController + 0x28D5) = 0` followed by `FUN_006BB9F0()` (`commit_pause_state`).

### Option 4: Match Rating & GK Save Balance (Optional / Configurable)
* **Hook Design:**
  * At kickoff (`0x00A21790`), adjust specific rating delta weights in `MATCH + 0xAB2C0..0xAB460` (e.g., defensive interceptions/tackles or GK save bonuses at `+0xAB37C..0xAB398`) via config flags.
