# UI, Media Interaction & Board Expectations Memory Map

Image Base `0x00400000`

---

## 1. Media Interaction & Inbox Locking (`media_helper.cpp`)

| Address | Signature | Purpose |
| :--- | :--- | :--- |
| `0x00DD5BB0` | `void __thiscall FUN_00dd5bb0(void* siString, const char* fmt, ...)` | `BuildLocalizedString` — formats localized UI strings; inner `SI_StringData*` is at `siString + 0x08`. |
| `0x00DD3DE0` | `void __thiscall FUN_00dd3de0(void* siStringData, int pos, const wchar_t* str)` | `SI_StringData::insert` — inserts UTF-16LE text (used to prepend `L"[+] "` to positive media options). |
| `0x004EF160` | `void* __cdecl FUN_004ef160()` | `GetHumanManager()` — returns `g_HumanManager` (`+0x10` = `Must Respond` continue-lock byte). |
| `0x00727100` | `int __thiscall FUN_00727100(void* inbox)` | `INBOX::get_news_count()` |
| `0x00727110` | `void* __thiscall FUN_00727110(void* inbox, int index)` | `INBOX::get_news_item(int index)` |
| `0x008D09B0` | `uint32_t __fastcall FUN_008d09b0(uintptr_t pNews)` | `NEWS_ITEM::build_media_packet` — serializes fourCC UI properties (`'comp'`, `'pcyr'`, `'pvwt'`, `'pmsi'`, `'pssi'`). Hooked in `media_helper.cpp` to sanitize `pNews + 0x94` to `0` whenever it holds a non-pointer flag (`< 0x10000`, e.g., `1` on national-team news items), preventing an access violation (`READ at 0x00000011` at `0x008D09ED`). |


### `NEWS_ITEM` Layout & Media Vtables

| Offset / Vtable | Value / Type | Description |
| :--- | :--- | :--- |
| `newsItem + 0x20` | `int16_t` | Response state (`-2` / `0xFFFE` = Must Respond, `-3`/`-4` = Optional, `0..9` = answered) |
| `newsItem + 0x22` | `uint8_t` | News item flags |
| `0x010A4554` | Vtable | Club journalist media prompt `NEWS_ITEM` |
| `0x012E7B4C` | Vtable | Pre/post-match journalist media prompt `NEWS_ITEM` |
| `0x010A45C4` | Vtable | National team journalist media prompt `NEWS_ITEM` |

---

## 2. Match Screen UI Automation (`match_helper.cpp`)

| Address | Signature | Purpose |
| :--- | :--- | :--- |
| `0x006E10B0` | `void* __thiscall FUN_006e10b0(void* screen, void* a1, void* a2, void* a3, void* a4)` | `HumanMatchScreen::ctor` — triggers background client clicks at `(47, 420)` (Split View) and `(43, 575)` (Play) once per match day. |
| `0x006E0330` | `void __thiscall FUN_006e0330(void* screen, uint32_t msgId, ...)` | `MATCH_SCREEN::receive_message` (`'slpv'` = `0x736C7076` switches to Split View). |

---

## 3. Board Season Expectations (`board_helper.cpp`)

| Address / Offset | Type / Signature | Description |
| :--- | :--- | :--- |
| `0x00440000` | `void __thiscall FUN_00440000(void* clubConfidence)` | `CLUB_CONFIDENCE::calc_season_expectations` — sets annual board targets on `CLUB_CONFIDENCE`. |
| `clubConfidence + 0x1C` | `TEAM*` | First Team pointer (`+0x54` = `current_division`, `+0x5C` = `last_division`, `+0x6C` = `int16_t` reputation) |
| `clubConfidence + 0x2C` | `uint8_t` | Expectation enum (`4` = Respectable Position, `5` = Relegation Battle, `6` = Stay Clear of Relegation, `7` = Safe Mid-Table) |
| `clubConfidence + 0x4A` / `+0x59` | `uint8_t` | Media / board predicted league finish |
| `clubConfidence + 0xF8` | `uint8_t` | Relegation subflag (`1` = avoid relegation, `0` = fight bravely against relegation) |
