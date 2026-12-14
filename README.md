Project Context: FM 2007 (fm.exe, 32-bit x86, base 0x00400000) dsound.dll Proxy Mod (MinHook + Zstd)
• Repo File: https://githubusercontent.com
• Active Hooks:
	1. 0x00E1B030 & 0x00E1B240: Zstandard save compression/decompression (with zlib fallback for old saves).
	2. 0x0076B520 (FINANCE_MANAGER::receive_message): Annual June 25 (dayOfYear >= 175) Dynamic League Reputation (COMP at outerDiv + 0xA0, reputation at +0x6C), Nation Reputation (NATION + 0x1C), and Dynamic Youth Rating (NATION + 0x1E), logged to fm07_reputation.log.
	3. 0x0076AD70: Dynamic TV & prize money scaling ((currentRep / baselineRep)^2, clamped [0.50x, 4.00x]) on non-transfer income payouts.
• Verified FM 2007 Struct Offsets: ADDR_G_DATABASE = 0x0183FE98 (+0x10 clubs table), CLUB::get_reputation = 0x00B55D50, CLUB::vtable[0x60/4] returns outerDiv, REAL_COMP embeds COMP at +0xA0 (+0x10C rep) and division_level at +0xE4.
