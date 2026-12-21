Image Base `0x00400000`

## Global Date Variables
- `0x0183FFD4` : `CURRENT_DATE` (`DATE` struct)
- `0x0183FFD8` : `CURRENT_DAY_OF_YEAR` (`int16_t`)
- `0x0183FFDA` : `CURRENT_YEAR` (`uint16_t`)
- `0x0183FFDC` : `CURRENT_HOUR` (`int8_t`)

## Key Functions
- `0x007577D0` : `void __thiscall CONTRACT_MANAGER::DailyTick(void* this, void* event)`
  - Runs on `0x47444154` (`'GDAT'`) at `0x4B0` (`1200`), iterating all `PERSON` entries via `0x00B15DC0(index)`.
- `0x00755FB0` : `void __thiscall CONTRACT_MANAGER::ProcessPersonContract(void* this, void* person, void** pContract, uint8_t* outHandled)`
  - Evaluates contract expiry against `0x0183FFD4`; sets state `0x0A` on exact expiry date, then resets to `0` for `NON_PLAYER` (`PLAYER == nullptr`).
- `0x0074E320` : `void __cdecl ReleaseExpiredContract(void* person, void** pContract)`
  - Releases expired `PLAYER` or `NON_PLAYER` deals, removes staff from `CLUB` (`vtable + 0x288`), dispatches expiry news (`0x005ED030`), updates human unemployed state (`0x008003D0`), and sets `*pContract = nullptr`.
- `0x005C55D0` : `void __thiscall CONTRACT::GetExpiryDate(void* contract, FMDate* outDate)`
- `0x0053EE30` : `void __fastcall FormatContractTypeString(void* contract)`
- `0x00DCF2E0` : `FMDate* __thiscall DATE::Construct(FMDate* this, int16_t day, uint16_t year)` (`day = 1, year = 0x076C` = Month-to-Month)
- `0x00401130` : `bool __thiscall DATE::operator==(const FMDate* this, const FMDate* other)`
- `0x00401190` : `bool __thiscall DATE::operator<(const FMDate* this, const FMDate* other)`
- `0x00B4DE50` : `PERSON* __thiscall CLUB::GetManager(void* this, char recursiveFallback)`
  - Returns `*(CLUB* + 0x70)` (current manager). When vacant (`nullptr`) and `recursiveFallback != 0`, falls back via `*(CLUB* + 0x38)` (`+0x64` vtable `+0x2C(0)`), which can pass `ECX = nullptr` into a recursive call when no parent/affiliate club exists. Hooked in `contract_helper.cpp` with a null-`this` guard.
- `0x0061AA70` : `void __thiscall NewsDialog::ctor(void* this, void* club, void* person, ...)`
  - Builds news/inbox view context; calls `CLUB::GetManager(1)` (`0x00B4DE50`) on `club` (`param_2`) and extracts the manager's virtual base subobject into `this + 0x38`.

## Struct Offsets & Vtable Slots

### `CONTRACT` / `FULL_CONTRACT`
- `+0x00` (`uint8_t`)  : Category (`0` = Standard, `1` = Loan, `2` = Trial)
- `+0x01` (`uint8_t`)  : Role (`7` = Manager/Chairman, `8` = Senior Dev, `9` = Dev)
- `+0x02` (`uint8_t`)  : Senior contract flag
- `+0x03` (`uint8_t`)  : Term (`0` = Part-Time, `1` = Full-Time, `2` = Youth, `5` = Non-Contract)
- `+0x08` (`void*`)    : Employing `CLUB*` or `NATION*`
- `+0x14` (`FMDate`)   : `ExpiryDate` (`+0x14` = `dayOfYear`, `+0x16` = `year`; `0x076C` = Month-to-Month)
- `+0x3C` (`uint8_t`)  : `FULL_CONTRACT` flags bitfield
- `+0x80` (`uint8_t`)  : `is_rolling_contract` (`1` = Rolling)
- `+0x81` (`uint8_t`)  : Special clause (`1` = Avoid Relegation, `2` = Achieve Promotion)
- 
### `CLUB` (Relevant Manager / Vacancy Offsets)
- `+0x38` (`void*`) : Club affiliations / parent-club container (`+0x64` = list ptr with vtable `+0x2C` getter; `+0x6C` = `int8_t` count)
- `+0x70` (`PERSON*`) : Current Manager (`nullptr` when vacant after `ReleaseExpiredContract`)

### `PERSON` (Virtual Base at `person + 4 + *(int32_t*)(*(uintptr_t*)(person + 4) + 4)`)
- `vtable + 0x60`  : `bool IsHuman()`
- `vtable + 0x16C` : `CONTRACT* GetContract()`
- `vtable + 0x284` : `CLUB* GetClub()`
- `vtable + 0x288` : `NON_PLAYER* GetNonPlayer()` / `LeaveClub()`
- `vtable + 0x290` : `PLAYER* GetPlayer()` (`nullptr` for non-playing staff/managers)

### `CONTRACT_MANAGER` Vtable (`0x012DA164`)
- `[0]` `0x00755D30` : Destructor
- `[4]` `0x007577D0` : `DailyTick`
