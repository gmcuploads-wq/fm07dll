#include "startup_profiler.h"
#include "MinHook.h"
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <atomic>
#include <unordered_map>

namespace {
    FILE* g_LogFile = nullptr;
    LARGE_INTEGER g_Freq{};
    LARGE_INTEGER g_StartTime{};
    std::atomic<bool> g_ProfilingActive{ false };
    CRITICAL_SECTION g_LogLock;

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

    inline uint32_t ComputeFmHash(const wchar_t* str, int len) {
        uint32_t h = 0;
        for (int i = 0; i < len; ++i) {
            h = ((h << 5) | (h >> 27)) ^ static_cast<uint16_t>(str[i]);
        }
        return h;
    }

    std::unordered_map<InternKey, void*, InternKeyHash> g_InternCache;
    std::atomic<uint64_t> g_CacheHits{ 0 };
    std::atomic<uint64_t> g_CacheMisses{ 0 };

    double GetElapsedMs() {
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        return (double)(now.QuadPart - g_StartTime.QuadPart) * 1000.0 / (double)g_Freq.QuadPart;
    }

    void LogEvent(const char* fmt, ...) {
        if (!g_LogFile) return;
        EnterCriticalSection(&g_LogLock);
        if (g_LogFile) {
            fprintf(g_LogFile, "[%8.2f ms] ", GetElapsedMs());
            va_list args;
            va_start(args, fmt);
            vfprintf(g_LogFile, fmt, args);
            va_end(args);
            fprintf(g_LogFile, "\n");
            fflush(g_LogFile);
        }
        LeaveCriticalSection(&g_LogLock);
    }

    void* __fastcall HookedInternString(void* thisPtr, void* /*edx*/, const wchar_t* str, int len) {
        if (!str || len < 0 || !thisPtr) {
            return fpOriginalInternString(thisPtr, str, len);
        }

        uint32_t h = ComputeFmHash(str, len);
        InternKey lookupKey{ thisPtr, h, len, str };

        auto it = g_InternCache.find(lookupKey);
        if (it != g_InternCache.end()) {
            g_CacheHits.fetch_add(1, std::memory_order_relaxed);
            return it->second;
        }

        g_CacheMisses.fetch_add(1, std::memory_order_relaxed);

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

    DWORD WINAPI WatchdogThread(LPVOID) {
        Sleep(10000);
        LogEvent("10s Summary -> Intern Hits: %llu | Misses: %llu",
            g_CacheHits.load(), g_CacheMisses.load());
        StartupProfiler::Shutdown();
        return 0;
    }
}

namespace StartupProfiler {
    void Init() {
        InitializeCriticalSection(&g_LogLock);
        QueryPerformanceFrequency(&g_Freq);
        QueryPerformanceCounter(&g_StartTime);

        g_InternCache.reserve(1048576);

        fopen_s(&g_LogFile, "fm07_startup.log", "w");
        g_ProfilingActive.store(true, std::memory_order_release);

        LogEvent("FastStringIntern initialized at 0x00DF7A90");

        MH_CreateHook(reinterpret_cast<LPVOID>(0x00DF7A90), &HookedInternString, reinterpret_cast<LPVOID*>(&fpOriginalInternString));
        MH_EnableHook(MH_ALL_HOOKS);

        HANDLE hThread = CreateThread(nullptr, 0, WatchdogThread, nullptr, 0, nullptr);
        if (hThread) CloseHandle(hThread);
    }

    void Shutdown() {
        if (!g_ProfilingActive.exchange(false, std::memory_order_acq_rel)) return;

        EnterCriticalSection(&g_LogLock);
        if (g_LogFile) {
            fprintf(g_LogFile, "\n=== SI_StringPool Constructor Dump (0x00DF7960..0x00DF7A90) ===\n");
            const uint8_t* p = reinterpret_cast<const uint8_t*>(0x00DF7960);
            for (size_t i = 0; i < 0x130; i += 16) {
                fprintf(g_LogFile, "0x%08X: ", static_cast<uint32_t>(0x00DF7960 + i));
                for (size_t j = 0; j < 16 && (i + j) < 0x130; ++j) {
                    fprintf(g_LogFile, "%02X ", p[i + j]);
                }
                fprintf(g_LogFile, "\n");
            }
            fclose(g_LogFile);
            g_LogFile = nullptr;
        }
        LeaveCriticalSection(&g_LogLock);
    }
}
