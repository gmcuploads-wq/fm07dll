#include "startup_profiler.h"
#include "MinHook.h"
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <atomic>
#include <vector>
#include <algorithm>
#include <unordered_map>

namespace {
    FILE* g_LogFile = nullptr;
    LARGE_INTEGER g_Freq{};
    LARGE_INTEGER g_StartTime{};
    std::atomic<bool> g_ProfilingActive{ false };
    DWORD g_MainThreadId = 0;
    HANDLE g_MainThreadHandle = nullptr;
    CRITICAL_SECTION g_LogLock;

    // Original FUN_00df7a90: void* __thiscall InternString(void* thisPtr, const wchar_t* str, int len)
    typedef void* (__thiscall* InternString_t)(void* thisPtr, const wchar_t* str, int len);
    InternString_t fpOriginalInternString = nullptr;

    // Fast O(1) lookup key: (pool thisPtr, 32-bit hash, exact length, permanent interned wchar_t*)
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

    // Exact match to FM 2007's hash function at 0x00E0C730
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

    // EIP sampling buckets to verify new startup profile after O(1) string pool fix
    std::unordered_map<uintptr_t, uint32_t> g_EipSamples;
    uint32_t g_TotalSamples = 0;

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

    // Hooked FUN_00df7a90 (O(1) on BOTH hits AND misses!)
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

        // Miss: we already know this string is unique.
        // Temporarily zero bucket[h & 0x1FFF] so original FUN_00df7a90 skips its ~75-node collision loop.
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
                // Re-attach the previous bucket chain to node->next (+0x04)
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

    DWORD WINAPI SamplerThread(LPVOID) {
        while (g_ProfilingActive.load(std::memory_order_relaxed)) {
            if (g_MainThreadHandle && SuspendThread(g_MainThreadHandle) != (DWORD)-1) {
                CONTEXT ctx{};
                ctx.ContextFlags = CONTEXT_CONTROL;
                if (GetThreadContext(g_MainThreadHandle, &ctx)) {
                    uintptr_t eip = ctx.Eip;
                    uintptr_t bucket = (eip >= 0x00400000 && eip <= 0x01900000) ? (eip & ~0x1F) : 0xFFFFFFFF;
                    EnterCriticalSection(&g_LogLock);
                    g_EipSamples[bucket]++;
                    g_TotalSamples++;
                    LeaveCriticalSection(&g_LogLock);
                }
                ResumeThread(g_MainThreadHandle);
            }

            if (GetElapsedMs() > 15000.0) {
                LogEvent("15s Benchmark Summary -> Intern Cache Hits: %llu | Misses (Unique Strings): %llu",
                    g_CacheHits.load(), g_CacheMisses.load());
                StartupProfiler::Shutdown();
                break;
            }
            Sleep(5);
        }
        return 0;
    }
}

namespace StartupProfiler {
    void Init() {
        InitializeCriticalSection(&g_LogLock);
        QueryPerformanceFrequency(&g_Freq);
        QueryPerformanceCounter(&g_StartTime);
        g_MainThreadId = GetCurrentThreadId();
        g_MainThreadHandle = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, g_MainThreadId);

        // Pre-allocate 1M buckets so 615k+ unique strings never trigger a mid-startup rehash
        g_InternCache.reserve(1048576);

        fopen_s(&g_LogFile, "fm07_startup.log", "w");
        g_ProfilingActive.store(true, std::memory_order_release);

        LogEvent("FastStringIntern (O(1) Hits+Misses) initialized at 0x00DF7A90");

        MH_CreateHook(reinterpret_cast<LPVOID>(0x00DF7A90), &HookedInternString, reinterpret_cast<LPVOID*>(&fpOriginalInternString));
        MH_EnableHook(MH_ALL_HOOKS);

        HANDLE hThread = CreateThread(nullptr, 0, SamplerThread, nullptr, 0, nullptr);
        if (hThread) CloseHandle(hThread);
    }

    void Shutdown() {
        if (!g_ProfilingActive.exchange(false, std::memory_order_acq_rel)) return;

        EnterCriticalSection(&g_LogLock);
        if (g_LogFile) {
            fprintf(g_LogFile, "\nFinal Intern Stats -> Hits: %llu | Misses: %llu\n",
                g_CacheHits.load(), g_CacheMisses.load());

            fprintf(g_LogFile, "\n=== Post-Patch Top Hotspots (EIP 32-byte buckets, %u total samples) ===\n", g_TotalSamples);
            std::vector<std::pair<uintptr_t, uint32_t>> sorted(g_EipSamples.begin(), g_EipSamples.end());
            std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.second > b.second; });

            for (size_t i = 0; i < sorted.size() && i < 15; ++i) {
                double pct = g_TotalSamples > 0 ? (sorted[i].second * 100.0 / g_TotalSamples) : 0.0;
                if (sorted[i].first == 0xFFFFFFFF) {
                    fprintf(g_LogFile, "#%02zu  [External DLL / Kernel / DirectX] : %4u samples (%5.1f%%)\n", i + 1, sorted[i].second, pct);
                } else {
                    fprintf(g_LogFile, "#%02zu  0x%08X                        : %4u samples (%5.1f%%)\n", i + 1, sorted[i].first, sorted[i].second, pct);
                }
            }
            fclose(g_LogFile);
            g_LogFile = nullptr;
        }
        LeaveCriticalSection(&g_LogLock);

        if (g_MainThreadHandle) {
            CloseHandle(g_MainThreadHandle);
            g_MainThreadHandle = nullptr;
        }
    }
}
