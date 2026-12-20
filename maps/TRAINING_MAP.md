# Training System Reverse-Engineering Map (`fm_patched.exe`, Base `0x00400000`)

## Core Functions

| Address | Symbol / Role | Calling Convention | Notes |
| :--- | :--- | :--- | :--- |
| `0x0086D2B0` | `TRAINING_MANAGER::update_player(PERSON* person, short force)` | `__thiscall` (`ECX = TRAINING_MANAGER*`) | Per-player training tick. Calls `0x0086BC80` to evaluate training happiness; if signed return `AL < 0`, penalizes the training progression multiplier (`fStack_60`). Also handles attribute progression/regression (`0x0086D7A2`–`0x0086D8F6`) and new position familiarity decay (`0x0086D98A`–`0x0086DA04`). |
| `0x0086BC80` | `TRAINING_MANAGER::evaluate_training_happiness(PLAYER* player, void* training_info)` | `__stdcall` (`RET 0x8`, `ECX` unused) | Evaluates 10 training categories (`0x00869E30`–`0x0086B370`), updates the player's `0x47` happiness record, and returns signed `int8_t` happiness level (`-100..+100`) in `AL`. |
| `0x00B7F520` | `PERSON::GetHappinessEntry(uint8_t type, int target_id)` | `__thiscall` (`ECX = person_base`) | Iterates `*(int**)(person_base + 0xB0)` for a matching happiness entry (`type == 0x47` for training). |
| `0x00868820` | `GetTrainingHappinessString(uint8_t concern_id)` | `__cdecl` / stack args | 41-entry switch table (`0x00`–`0x28`, jump table at `0x00868AF0`) mapping training concern enums to localized UI strings (`0x012F5978`–`0x012F6B80`). |
| `0x0093B900` | `PlayerTrainingPanel::UpdateWidgets()` | `__thiscall` | Renders the `player_training` UI panel (`'happ'` widget at `0x0093BE8E` calls `0x00868820` using `*(uint8_t*)(panel + 0x182)`). |

## Struct Layouts & Virtual Base Offsets

### `PLAYER*` -> `PERSON*` Virtual Base Adjustment
To obtain `person_base` (`ECX` for `0x00B7F520`) from the `PLAYER*` sub-object passed into `0x0086BC80` (verified at `0x0086BF7C`–`0x0086BF86`):
```cpp
uintptr_t vbptr = *reinterpret_cast<uintptr_t*>(player + 4);
int32_t vb_offset = *reinterpret_cast<int32_t*>(vbptr + 8);
uintptr_t person_base = player + 4 + static_cast<uintptr_t>(vb_offset);
```

### Happiness Entry Struct (`type == 0x47`, returned by `0x00B7F520`)

| Offset | Type | Field |
| :--- | :--- | :--- |
| `+0x00` | `int32_t` | Target ID (`0` for general training) |
| `+0x05` | `uint8_t` | Happiness category (`0x47` = Training) |
| `+0x06` | `int8_t` | Training happiness level (`-100` to `+100`) |
| `+0x07` | `uint8_t` | Training concern enum (`0x00`–`0x28`) |

## Training Concern Enum Table (`0x00868820`)

| Enum ID | Sentiment | Description |
| :--- | :--- | :--- |
| `0x00` | Positive | `"Happy with his training schedule"` (`0x012F6B80`) |
| `0x04` | Positive | `"Is happy that the club have a dedicated goalkeeping coach"` (`0x012F69B0`) |
| `0x0D` | Positive | `"Is happy that the club have a dedicated fitness coach"` (`0x012F65B0`) |
| `0x01`–`0x03`, `0x05`–`0x0C`, `0x0E`–`0x28` | Negative | Workload, coach quality, missing category coach, and position-training complaints (e.g., `0x0F` = `"Unhappy with the level of training he is getting"`, `0x10` = `"Unhappy with the high training workload"`). |
