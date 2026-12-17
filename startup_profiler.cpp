#include "startup_profiler.h"
#include "MinHook.h"
#include <cstdint>
#include <cstring>
#include <unordered_map>

namespace {
    // Original FUN_00df7a90: void* __thiscall InternString(void* thisPtr, const wchar_t* str, int len)
    typedef void* (__thiscall* InternString_t)(void* thisPtr, const wchar_t* str, int len);
    InternString_t fpOriginalInternString = nullptr;

    struct InternKey {
        void* pool;
        uint32_t hash;
        int len;
        const wchar_t* ptr;

        bool operator==(const InternKey& other) const {
            if (pool != other.pool || hash != other.hash || len != other.len) return false;
            if (ptr == other.ptr || len == 0) return true;
            return wmemcmp(ptr, other.ptr, len) == 0;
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

    std::unordered_map<InternKey, void*, InternKeyHash> g_InternCache;

    // O(1) replacement wrapper for FUN_00df7a90 (eliminates 8,192-bucket collision walks)
    void* __fastcall HookedInternString(void* thisPtr, void* /*edx*/, const wchar_t* str, int len) {
        if (!str || len < 0 || !thisPtr) {
            return fpOriginalInternString(thisPtr, str, len);
        }

        uint32_t h = ComputeFmHash(str, len);
        InternKey lookupKey{ thisPtr, h, len, str };

        auto it = g_InternCache.find(lookupKey);
        if (it != g_InternCache.end()) {
            return it->second;
        }

        // Temporarily clear bucket[h & 0x1FFF] so original FUN_00df7a90 skips its ~75-node collision walk
        void** bucketTable = *reinterpret_cast<void***>(reinterpret_cast<uintptr_t>(thisPtr) + 0x10);
        void* savedHead = nullptr;
        uint32_t bucketIdx = h & 0x1FFF;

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
        return node;
    }
}

namespace StartupProfiler {
    void Init() {
        g_InternCache.reserve(1048576);
        MH_CreateHook(
            reinterpret_cast<LPVOID>(0x00DF7A90),
            &HookedInternString,
            reinterpret_cast<LPVOID*>(&fpOriginalInternString)
        );
    }

    void Shutdown() {
        g_InternCache.clear();
    }
}
