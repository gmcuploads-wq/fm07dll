# FM 2007 Modernization & AI Enhancement Patch (`dsound.dll`)

An x86 DLL proxy (`dsound.dll`) for **Football Manager 2007 (v7.0.2, `fm_patched.exe` image base `0x00400000`)** built with MinHook that modernizes save-game compression, enhances 2D match-engine AI decision-making, seeds realistic hidden attributes on regenerated staff, and displays Current Ability (`CA`) and Potential Ability (`PA`) cleanly across Squad Views and Player Profiles.

---

## Installation

1. Build the project in **Release | Win32 (x86)** to produce `dsound.dll`.
2. Copy `dsound.dll` and `fm07_fixes.ini` into your Football Manager 2007 root directory (next to `fm_patched.exe`).
3. Launch `fm_patched.exe` normally. All features are toggled via `fm07_fixes.ini` without modifying the executable on disk.

---

## Configuration (`fm07_fixes.ini`)

```ini
[Compression]
EnableZstd=1
CompressionLevel=3

[MatchAI]
SmartSubstitutions=1
AdaptiveAIMentality=1
SquarePassPriority=1
BetterCrossTargeting=1
LongShotDiscipline=1
ThroughBallVision=1

[Training]
DisableNegativeTrainingEffects=1

[Regen]
RegenStaffAttributes=1

[UI]
ShowCAAndPAInProfile=1

[Contracts]
ForceContractExpiryRelease=1
ApplyToHuman=1

[Logging]
DebugLogging=0
```

---

## Features

### 1. Save Compression & Bloat Reduction (`save_helper.cpp`)

- **Zstandard Stream Compression:** Replaces legacy `zlib` save-stream compression (`0x00E1B030` / `0x00E1B240`) with Zstandard (`level 3`) for sub-archives `>= 64 KB`, while keeping automatic `zlib` fallback for existing vanilla `.fm` saves.
- **Match Replay (`.msa`) Pruning:** Hooks `FUN_00de4fb0` (`0x00DE4FB0`, return site `0x0046FF67`) during save stage `0x25` (`'%'`) to skip packing cached `pks_*.msa` 2D match replay archives into the `.fm` container, cutting save file sizes by ~35–40% (~45 MB on multi-season saves) without affecting fixture results or player histories.

### 2. 2D Match-Engine AI Enhancements (`[MatchAI]`)
* **`SmartSubstitutions`**: Reduces the AI substitution cooldown (`team + 0xA08`) when an on-pitch outfielder (`+0xAD4 == 1`) drops below `60%` condition after the 55th minute or `50%` after halftime, preventing late-game exhaustion collapses.
* **`AdaptiveAIMentality`**: Adjusts AI tactical mentality (`+0x986`), tempo (`+0x989`), and closing down (`+0x98C`) in the closing stages—pushing `+2` mentality/pressing and `+1` tempo when trailing by 1 goal from the 70th minute (within `3500` reputation), and tightening `-2` mentality/tempo when protecting a 1-goal lead from the 80th minute.
* **`SquarePassPriority`**: Rewards square cutbacks (`+420 + (Teamwork + Decisions) * 10`) when an attacker reaches the byline/wide box (`distToGoalLine < 180`, `lateralOffset > 125`) and a teammate is open centrally (`targetLateralOffset < 140`).
* **`BetterCrossTargeting`**: Intercepts open-play crosses (`actionId == 0x69`) and redirects the target to an on-pitch teammate in the box (`tDistY < 180`, `tLatX < 155`) with a significantly higher aerial profile (`Heading*2 + Jumping*2 + Strength + OffTheBall`).
* **`LongShotDiscipline`**: Encourages poor-to-average long shooters (`LongShots < 58` on the `0..100` match scale, `~12/20`, with slider `< 15`) in the `200..380` unit (`18m..35m`) zone to lay off progressive passes into space rather than taking low-percentage shots.
* **`ThroughBallVision`**: Boosts open-play through-balls (`actionId == 0x68`) by `+110 + (VisionSum - 40) * 10` for creative playmakers (`Creativity + Passing + Decisions >= 40`) splitting the defense (`targetDistToGoalLine + 35 < distToGoalLine`).

### 3. Regen Staff Attribute Seeding (`[Regen]`)
* **`RegenStaffAttributes`**: Hooks `NON_PLAYER` construction (`0x00823990`) to seed non-zero baseline coaching and judging attributes (`0x1C..0x23`) on newly generated staff members instead of leaving them uninitialized.

### 4. CA & PA UI Display (`[UI]`)
* **`ShowCAAndPAInProfile`**: Displays Current Ability (`CA`) in place of Height across Squad Views, Search/Shortlist tables (`0x009D4BB0`), and Player Profiles (`0x00546760`), and strips the `" cm"` (`0x012BDBBC`) and `" kg"` (`0x012C3FE4`) unit strings so `CA` and `PA` appear as clean integers.

### 5. Per-Match Telemetry (`[Logging]`)
* **`DebugLogging`**: When set to `1`, writes one deduplicated summary line per completed full-detail match to `fm07_match_ai.log`. Keep at `0` during normal play for zero disk I/O overhead.

### 6. Hard Contract Expiry (`contract_helper.cpp`)

- **ForceContractExpiryRelease**: Intercepts `CONTRACT_MANAGER::ProcessPersonContract` (`0x00755FB0`) during the daily `12:00` (`0x4B0`) date tick so fixed-term staff and manager contracts (`PLAYER == nullptr`) end on their expiry date instead of rolling over forever. Expired deals (`ExpiryDate <= CurrentDate`, excluding `1900` / `0x076C` rolling deals) call `ReleaseExpiredContract` (`0x0074E320`), freeing the staff member, creating a club vacancy, and sending standard expiry news.
- **ApplyToHuman**: When set to `1`, applies hard contract expiry to the human manager (`PERSON::IsHuman` at vtable `+0x60`), transitioning your profile cleanly to Unemployed if all renewal offers are rejected. Set to `0` to enforce hard expiry on AI staff and managers only.

### 7. Training Happiness & Morale Protection ( `training_helper.cpp` )

- **DisableNegativeTrainingEffects**: Hooks `TRAINING_MANAGER::evaluate_training_happiness` (`0x0086BC80`, `__stdcall`) to prevent negative training happiness scores (`< 0` in `AL`) and suppress negative training concern enums (`0x01`–`0x28`, such as *"Unhappy with the level of training he is getting"* or *"Unhappy with the high training workload"*). Positive statuses (`0x00` happy with schedule, `0x04` dedicated goalkeeping coach, `0x0D` dedicated fitness coach) are preserved, while stored player happiness entries (`type == 0x47`, retrieved via `PERSON::GetHappinessEntry` at `0x00B7F520`) are clamped to neutral (`0`) so `TRAINING_MANAGER::update_player` (`0x0086D2B0`) applies zero progression penalties.
