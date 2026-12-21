#include "media_helper.h"
#include "media_prefixes.h"
#include "config.h"
#include <Windows.h>
#include "MinHook.h"
#include <cstdint>
#include <cstring>
#include <cstdio>

typedef int(__thiscall* tBuildLocalizedString)(void* pThis, const char* str, int arg3);
static tBuildLocalizedString oBuildLocalizedString = nullptr;

static bool IsSafePtr(uintptr_t addr, size_t size) {
    if (addr < 0x10000 || addr > 0x7FFEFFFF || size == 0 || addr > UINTPTR_MAX - size) {
        return false;
    }

    uintptr_t cur = addr;
    uintptr_t end = addr + size;
    while (cur < end) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(cur), &mbi, sizeof(mbi)) == 0) {
            return false;
        }
        if (mbi.State != MEM_COMMIT) {
            return false;
        }
        DWORD prot = mbi.Protect & 0xFF;
        bool readable = (prot == PAGE_READONLY || prot == PAGE_READWRITE ||
                         prot == PAGE_WRITECOPY || prot == PAGE_EXECUTE_READ ||
                         prot == PAGE_EXECUTE_READWRITE || prot == PAGE_EXECUTE_WRITECOPY);
        if (!readable) {
            return false;
        }
        uintptr_t regionEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (regionEnd <= cur) {
            return false;
        }
        cur = regionEnd;
    }
    return true;
}

static bool PrefixMatchesWithWildcard(const char* str, const char* prefix) {
    while (*prefix) {
        if (std::strncmp(prefix, "<%person#", 9) == 0 && prefix[9] >= '1' && prefix[9] <= '9') {
            if (std::strncmp(str, "<%person#", 9) != 0 || str[9] < '1' || str[9] > '9') {
                return false;
            }
            prefix += 10;
            str += 10;
            continue;
        }
        if (std::strncmp(prefix, "<%team#", 7) == 0 && prefix[7] >= '1' && prefix[7] <= '9') {
            if (std::strncmp(str, "<%team#", 7) == 0 && str[7] >= '1' && str[7] <= '9') {
                prefix += 8;
                str += 8;
                continue;
            }
            if (std::strncmp(str, "<%club#", 7) == 0 && str[7] >= '1' && str[7] <= '9') {
                prefix += 8;
                str += 8;
                continue;
            }
            return false;
        }
        if (*str != *prefix) {
            return false;
        }
        ++str;
        ++prefix;
    }
    return true;
}

static bool IsPositiveMediaChoice(const char* str) {
    uintptr_t addr = reinterpret_cast<uintptr_t>(str);
    if (!IsSafePtr(addr, 16)) {
        return false;
    }
    if (std::strncmp(str, "{upper}", 7) == 0) {
        str += 7;
    }
    for (const char* prefix : kPositiveMediaPrefixes) {
        if (PrefixMatchesWithWildcard(str, prefix)) {
            return true;
        }
    }
    return false;
}

typedef void* (__thiscall* tStringInsert)(void* pInnerStr, int index, const char* prefix, int count);
static const tStringInsert fnStringInsert = reinterpret_cast<tStringInsert>(0x00DD3DE0);

static int __fastcall hkBuildLocalizedString(void* pThis, void* /*edx*/, const char* str, int arg3) {
    bool isPos = (g_Config.MediaHelper && str && IsPositiveMediaChoice(str));
    int ret = oBuildLocalizedString(pThis, str, arg3);
    if (isPos && IsSafePtr(reinterpret_cast<uintptr_t>(pThis), 12)) {
        void** ppInner = reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(pThis) + 8);
        if (*ppInner) {
            void* newBuf = fnStringInsert(*ppInner, 0, "[+] ", 4);
            if (newBuf) {
                *ppInner = newBuf;
            }
        }
    }
    return ret;
}

typedef void* (__cdecl* tGetHumanManager)(uint8_t flag);
typedef int16_t(__thiscall* tGetNewsCount)(void* pInbox);
typedef void* (__thiscall* tGetNewsItem)(void* pInbox, int index);

static tGetHumanManager oGetHumanManager = nullptr;
static const tGetNewsCount fnGetNewsCount = reinterpret_cast<tGetNewsCount>(0x00727100);
static const tGetNewsItem fnGetNewsItem = reinterpret_cast<tGetNewsItem>(0x00727110);

static bool g_ForcedMustRespond = false;

static bool IsValidCompObject(uintptr_t compPtr) {
    if (!IsSafePtr(compPtr, 4) || (compPtr & 0x3) != 0) {
        return false;
    }
    uintptr_t vtable = *reinterpret_cast<uintptr_t*>(compPtr);
    if (!IsSafePtr(vtable, 0x14) || (vtable & 0x3) != 0) {
        return false;
    }
    uintptr_t fnPtr = *reinterpret_cast<uintptr_t*>(vtable + 0x10);
    return IsSafePtr(fnPtr, 4);
}

static void ScanAndLockMustRespond(void* pHumanMgr) {
    __try {
        bool hasUnansweredMedia = false;
        int16_t count = fnGetNewsCount(pHumanMgr);
        int start = (count > 150) ? (count - 150) : 0;
        for (int i = start; i < count; ++i) {
            void* pNews = fnGetNewsItem(pHumanMgr, i);
            if (!pNews) continue;
            uintptr_t vtable = *reinterpret_cast<uintptr_t*>(pNews);
            if (vtable == 0x010A4554 || vtable == 0x012E7B4C || vtable == 0x010A45C4) {
                uintptr_t compOrFlag = *reinterpret_cast<uintptr_t*>(reinterpret_cast<uintptr_t>(pNews) + 0x94);
                bool hasCorruptCompPtr = (compOrFlag != 0 && !IsValidCompObject(compOrFlag));

                int16_t* pState = reinterpret_cast<int16_t*>(reinterpret_cast<uintptr_t>(pNews) + 0x20);
                if (!hasCorruptCompPtr && (*pState == -3 || *pState == -4)) {
                    *pState = -2;
                }
                if (!hasCorruptCompPtr && *pState == -2) {
                    hasUnansweredMedia = true;
                }
            }
        }

        uint8_t* pMustRespondLock = reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(pHumanMgr) + 0x10);
        if (hasUnansweredMedia) {
            if (*pMustRespondLock == 0) {
                *pMustRespondLock = 1;
                g_ForcedMustRespond = true;
            }
        } else if (g_ForcedMustRespond) {
            *pMustRespondLock = 0;
            g_ForcedMustRespond = false;
        }
    } __except (1) {
    }
}

static void* __cdecl hkGetHumanManager(uint8_t flag) {
    void* pHumanMgr = oGetHumanManager(flag);
    if (g_Config.MediaHelper && flag == 1 && pHumanMgr) {
        ScanAndLockMustRespond(pHumanMgr);
    }
    return pHumanMgr;
}

typedef uint32_t(__fastcall* tBuildMediaNewsPacket)(uintptr_t pNews, uintptr_t edx);
static tBuildMediaNewsPacket oBuildMediaNewsPacket = nullptr;

static uint32_t __fastcall hkBuildMediaNewsPacket(uintptr_t pNews, uintptr_t edx) {
    if (IsSafePtr(pNews, 0x98)) {
        uintptr_t* pComp = reinterpret_cast<uintptr_t*>(pNews + 0x94);
        if (*pComp != 0 && !IsValidCompObject(*pComp)) {
            *pComp = 0; // Forces 0x008D09E9 (JZ 0x008D09F2) -> uVar1 = 0xFFFFFFFF
        }
    }
    return oBuildMediaNewsPacket(pNews, edx);
}

void InitMediaCrashGuard() {
    MH_CreateHook(
        reinterpret_cast<LPVOID>(0x008D09B0),
        reinterpret_cast<LPVOID>(&hkBuildMediaNewsPacket),
        reinterpret_cast<LPVOID*>(&oBuildMediaNewsPacket)
    );
}

void InitMediaHelperHooks() {
    if (!g_Config.MediaHelper) {
        return;
    }

    MH_CreateHook(
        reinterpret_cast<LPVOID>(0x00DD5BB0),
        reinterpret_cast<LPVOID>(&hkBuildLocalizedString),
        reinterpret_cast<LPVOID*>(&oBuildLocalizedString)
    );
    MH_CreateHook(
        reinterpret_cast<LPVOID>(0x004EF160),
        reinterpret_cast<LPVOID>(&hkGetHumanManager),
        reinterpret_cast<LPVOID*>(&oGetHumanManager)
    );
}
