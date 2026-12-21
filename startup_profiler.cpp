#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "startup_profiler.h"
#include "MinHook.h"
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <unordered_map>

namespace {
    constexpr uintptr_t ADDR_INTERN_STRING = 0x00DF7A90;

    // Original FUN_00df7a90: void* __thiscall InternString(void* thisPtr, const wchar_t* str, int len)
    using InternString_t = void* (__thiscall*)(void* thisPtr, const wchar_t* str, int len);
    InternString_t fpOriginalInternString = nullptr;

    CRITICAL_SECTION s_InternLock;
    bool s_LockInitialized = false;

    struct InternKey {
        void* pool;
        uint32_t hash;
        int len;
        const wchar_t* ptr;

        bool operator==(const InternKey& other) const {
            if (pool != other.pool || hash != other.hash || len != other.len) return false;
            if (ptr == other.ptr || len == 0) return true;
            return wmemcmp(ptr, other.ptr, static_cast<size_t>(len)) == 0;
        }
    };

    struct InternKeyHash {
        size_t operator()(const InternKey& k) const noexcept {
            size_t h = static_cast<size_t>(k.hash) ^ (reinterpret_cast<uintptr_t>(k.pool) >> 4);
            h ^= static_cast<size_t>(k.len) * 0x9E3779B9u;
            return h;
        }
    };

    // Matches FM 2007's native string hash at 0x00E0C730
    inline uint32_t ComputeFmHash(const wchar_t* str, int len) {
        uint32_t h = 0;
        for (int i = 0; i < len; ++i) {
            h = ((h << 5) | (h >> 27)) ^ static_cast<uint16_t>(str[i]);
        }
        return h;
    }

    // Track each pool's bucketTable pointer so we detect if a pool is destroyed/reset
    std::unordered_map<void*, void**> s_PoolTables;
    std::unordered_map<InternKey, void*, InternKeyHash> g_InternCache;

    void PurgePoolEntriesLocked(void* pool) {
        for (auto it = g_InternCache.begin(); it != g_InternCache.end(); ) {
            if (it->first.pool == pool) {
                it = g_InternCache.erase(it);
            } else {
                ++it;
            }
        }
    }

    // O(1) replacement wrapper for FUN_00df7a90 (eliminates 8,192-bucket collision walks)
    void* __fastcall HookedInternString(void* thisPtr, void* /*edx*/, const wchar_t* str, int len) {
        if (!str || len < 0 || !thisPtr || !s_LockInitialized) {
            return fpOriginalInternString(thisPtr, str, len);
        }

        uint32_t h = ComputeFmHash(str, len);
        uint32_t bucketIdx = h & 0x1FFF;

        EnterCriticalSection(&s_InternLock);

        void** bucketTable = *reinterpret_cast<void***>(reinterpret_cast<uintptr_t>(thisPtr) + 0x10);
        auto poolIt = s_PoolTables.find(thisPtr);
        if (poolIt == s_PoolTables.end()) {
            s_PoolTables[thisPtr] = bucketTable;
        } else if (poolIt->second != bucketTable) {
            // String pool was reinitialized with a new bucket table; purge stale pointers
            PurgePoolEntriesLocked(thisPtr);
            poolIt->second = bucketTable;
        }

        InternKey lookupKey{ thisPtr, h, len, str };
        auto it = g_InternCache.find(lookupKey);
        if (it != g_InternCache.end()) {
            // Verify the bucket itself wasn't cleared by a pool reset
            if (bucketTable == nullptr || bucketTable[bucketIdx] != nullptr) {
                void* cachedNode = it->second;
                LeaveCriticalSection(&s_InternLock);
                return cachedNode;
            }
            PurgePoolEntriesLocked(thisPtr);
        }

        // Temporarily clear bucket[h & 0x1FFF] so original FUN_00df7a90 skips its collision walk
        void* savedHead = nullptr;
        if (bucketTable) {
            savedHead = bucketTable[bucketIdx];
            bucketTable[bucketIdx] = nullptr;
        }

        void* node = fpOriginalInternString(thisPtr, str, len);

        if (bucketTable && savedHead) {
            if (node) {
                *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(node) + 0x04) = savedHead;
            } else {
                bucketTable[bucketIdx] = savedHead;
            }
        }

        if (node) {
            const wchar_t* permStr = reinterpret_cast<const wchar_t*>(reinterpret_cast<uintptr_t>(node) + 0x10);
            InternKey storedKey{ thisPtr, h, len, permStr };
            g_InternCache.emplace(storedKey, node);
        }

        LeaveCriticalSection(&s_InternLock);
        return node;
    }
}

namespace StartupProfiler {
    void Init() {
        if (!s_LockInitialized) {
            InitializeCriticalSection(&s_InternLock);
            s_LockInitialized = true;
        }

        EnterCriticalSection(&s_InternLock);
        g_InternCache.reserve(131072);
        LeaveCriticalSection(&s_InternLock);

        MH_CreateHook(
            reinterpret_cast<LPVOID>(ADDR_INTERN_STRING),
            reinterpret_cast<LPVOID>(&HookedInternString),
            reinterpret_cast<LPVOID*>(&fpOriginalInternString)
        );
    }

    void Shutdown() {
        if (fpOriginalInternString) {
            MH_RemoveHook(reinterpret_cast<LPVOID>(ADDR_INTERN_STRING));
            fpOriginalInternString = nullptr;
        }

        if (s_LockInitialized) {
            EnterCriticalSection(&s_InternLock);
            g_InternCache.clear();
            s_PoolTables.clear();
            LeaveCriticalSection(&s_InternLock);
            DeleteCriticalSection(&s_InternLock);
            s_LockInitialized = false;
        }
    }
}
