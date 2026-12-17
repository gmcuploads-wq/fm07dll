#include "startup_profiler.h"
#include "MinHook.h"
#include <mmsystem.h>
#include <intrin.h>
#include <cstdio>
#include <cstdint>
#include <atomic>
#include <vector>
#include <algorithm>
#include <unordered_map>

#pragma comment(lib, "winmm.lib")

namespace {
    FILE* g_LogFile = nullptr;
    LARGE_INTEGER g_Freq{};
    LARGE_INTEGER g_StartTime{};
    std::atomic<bool> g_ProfilingActive{ false };
    DWORD g_MainThreadId = 0;
    HANDLE g_MainThreadHandle = nullptr;
    CRITICAL_SECTION g_LogLock;

    // Stats counters
    std::atomic<uint32_t> g_CreateFileWCount{ 0 };
    std::atomic<uint32_t> g_CreateFileACount{ 0 };
    std::atomic<uint32_t> g_ReadFileCount{ 0 };
    std::atomic<uint64_t> g_ReadFileBytes{ 0 };
    std::atomic<uint32_t> g_DecompressCalls{ 0 };

    // EIP sampling buckets (grouped to 16-byte alignment to cluster hot loops/functions)
    std::unordered_map<uintptr_t, uint32_t> g_EipSamples;
    uint32_t g_TotalSamples = 0;

    typedef HANDLE(WINAPI* CreateFileW_t)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
    typedef HANDLE(WINAPI* CreateFileA_t)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
    typedef BOOL(WINAPI* ReadFile_t)(HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);
    typedef HWND(WINAPI* CreateWindowExA_t)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
    typedef int(__thiscall* ReadCompressedStream_t)(void* thisPtr, void* outBuf, int maxLen);

    CreateFileW_t fpOriginalCreateFileW = nullptr;
    CreateFileA_t fpOriginalCreateFileA = nullptr;
    ReadFile_t fpOriginalReadFile = nullptr;
    CreateWindowExA_t fpOriginalCreateWindowExA = nullptr;
    ReadCompressedStream_t fpOriginalReadCompressedStream = nullptr;

    double GetElapsedMs() {
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        return (double)(now.QuadPart - g_StartTime.QuadPart) * 1000.0 / (double)g_Freq.QuadPart;
    }

    void LogEvent(const char* fmt, ...) {
        if (!g_ProfilingActive.load(std::memory_order_relaxed) || !g_LogFile) return;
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

    HANDLE WINAPI HookedCreateFileW(
        LPCWSTR lpFileName, DWORD dwDesiredAccess, DWORD dwShareMode,
        LPSECURITY_ATTRIBUTES lpSecurityAttributes, DWORD dwCreationDisposition,
        DWORD dwFlagsAndAttributes, HANDLE hTemplateFile) {
        if (g_ProfilingActive.load(std::memory_order_relaxed)) {
            uint32_t count = ++g_CreateFileWCount;
            if (count == 1 || count % 500 == 0) {
                LogEvent("CreateFileW #%u: %ls", count, lpFileName ? lpFileName : L"(null)");
            }
        }
        return fpOriginalCreateFileW(lpFileName, dwDesiredAccess, dwShareMode, lpSecurityAttributes, dwCreationDisposition, dwFlagsAndAttributes, hTemplateFile);
    }

    HANDLE WINAPI HookedCreateFileA(
        LPCSTR lpFileName, DWORD dwDesiredAccess, DWORD dwShareMode,
        LPSECURITY_ATTRIBUTES lpSecurityAttributes, DWORD dwCreationDisposition,
        DWORD dwFlagsAndAttributes, HANDLE hTemplateFile) {
        if (g_ProfilingActive.load(std::memory_order_relaxed)) {
            uint32_t count = ++g_CreateFileACount;
            if (count == 1 || count % 500 == 0) {
                LogEvent("CreateFileA #%u: %s", count, lpFileName ? lpFileName : "(null)");
            }
        }
        return fpOriginalCreateFileA(lpFileName, dwDesiredAccess, dwShareMode, lpSecurityAttributes, dwCreationDisposition, dwFlagsAndAttributes, hTemplateFile);
    }

    BOOL WINAPI HookedReadFile(
        HANDLE hFile, LPVOID lpBuffer, DWORD nNumberOfBytesToRead,
        LPDWORD lpNumberOfBytesRead, LPOVERLAPPED lpOverlapped) {
        DWORD bytesRead = 0;
        BOOL res = fpOriginalReadFile(hFile, lpBuffer, nNumberOfBytesToRead, &bytesRead, lpOverlapped);
        if (lpNumberOfBytesRead) *lpNumberOfBytesRead = bytesRead;
        if (g_ProfilingActive.load(std::memory_order_relaxed) && res) {
            g_ReadFileCount.fetch_add(1, std::memory_order_relaxed);
            g_ReadFileBytes.fetch_add(bytesRead, std::memory_order_relaxed);
        }
        return res;
    }

    HWND WINAPI HookedCreateWindowExA(
        DWORD dwExStyle, LPCSTR lpClassName, LPCSTR lpWindowName, DWORD dwStyle,
        int X, int Y, int nWidth, int nHeight, HWND hWndParent, HMENU hMenu,
        HINSTANCE hInstance, LPVOID lpParam) {
        HWND hwnd = fpOriginalCreateWindowExA(dwExStyle, lpClassName, lpWindowName, dwStyle, X, Y, nWidth, nHeight, hWndParent, hMenu, hInstance, lpParam);
        if (g_ProfilingActive.load(std::memory_order_relaxed) && nWidth >= 640 && nHeight >= 480) {
            LogEvent("Main Window Created: '%s' (%dx%d)", lpWindowName ? lpWindowName : "", nWidth, nHeight);
        }
        return hwnd;
    }

    int __fastcall HookedReadCompressedStream(void* thisPtr, void* /*edx*/, void* outBuf, int maxLen) {
        if (g_ProfilingActive.load(std::memory_order_relaxed)) {
            g_DecompressCalls.fetch_add(1, std::memory_order_relaxed);
        }
        return fpOriginalReadCompressedStream(thisPtr, outBuf, maxLen);
    }

    DWORD WINAPI SamplerThread(LPVOID) {
        while (g_ProfilingActive.load(std::memory_order_relaxed)) {
            if (g_MainThreadHandle && SuspendThread(g_MainThreadHandle) != (DWORD)-1) {
                CONTEXT ctx{};
                ctx.ContextFlags = CONTEXT_CONTROL;
                if (GetThreadContext(g_MainThreadHandle, &ctx)) {
                    uintptr_t eip = ctx.Eip;
                    // Bucket to 32-byte blocks to identify hot functions in fm.exe
                    uintptr_t bucket = (eip >= 0x00400000 && eip <= 0x01900000) ? (eip & ~0x1F) : 0xFFFFFFFF;
                    EnterCriticalSection(&g_LogLock);
                    g_EipSamples[bucket]++;
                    g_TotalSamples++;
                    LeaveCriticalSection(&g_LogLock);
                }
                ResumeThread(g_MainThreadHandle);
            }

            if (GetElapsedMs() > 22000.0) {
                LogEvent("Stopping profiler at 22s");
                StartupProfiler::Shutdown();
                break;
            }
            Sleep(5); // Sample every 5ms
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

        fopen_s(&g_LogFile, "fm07_startup.log", "w");
        g_ProfilingActive.store(true, std::memory_order_release);

        LogEvent("Deep StartupProfiler initialized (MainThreadId=%u)", g_MainThreadId);

        MH_CreateHookApi(L"kernel32.dll", "CreateFileW", &HookedCreateFileW, reinterpret_cast<LPVOID*>(&fpOriginalCreateFileW));
        MH_CreateHookApi(L"kernel32.dll", "CreateFileA", &HookedCreateFileA, reinterpret_cast<LPVOID*>(&fpOriginalCreateFileA));
        MH_CreateHookApi(L"kernel32.dll", "ReadFile", &HookedReadFile, reinterpret_cast<LPVOID*>(&fpOriginalReadFile));
        MH_CreateHookApi(L"user32.dll", "CreateWindowExA", &HookedCreateWindowExA, reinterpret_cast<LPVOID*>(&fpOriginalCreateWindowExA));
        MH_CreateHook(reinterpret_cast<LPVOID>(0x00E1B240), &HookedReadCompressedStream, reinterpret_cast<LPVOID*>(&fpOriginalReadCompressedStream));

        MH_EnableHook(MH_ALL_HOOKS);

        HANDLE hThread = CreateThread(nullptr, 0, SamplerThread, nullptr, 0, nullptr);
        if (hThread) CloseHandle(hThread);
    }

    void Shutdown() {
        if (!g_ProfilingActive.exchange(false, std::memory_order_acq_rel)) return;

        EnterCriticalSection(&g_LogLock);
        if (g_LogFile) {
            fprintf(g_LogFile, "\n=== Startup I/O Summary ===\n");
            fprintf(g_LogFile, "CreateFileW calls : %u\n", g_CreateFileWCount.load());
            fprintf(g_LogFile, "CreateFileA calls : %u\n", g_CreateFileACount.load());
            fprintf(g_LogFile, "ReadFile calls    : %u (%.2f MB total)\n",
                g_ReadFileCount.load(), g_ReadFileBytes.load() / (1024.0 * 1024.0));
            fprintf(g_LogFile, "Decompress calls  : %u (0x00E1B240)\n", g_DecompressCalls.load());

            fprintf(g_LogFile, "\n=== Top Hotspots (EIP 32-byte buckets, %u total samples) ===\n", g_TotalSamples);
            std::vector<std::pair<uintptr_t, uint32_t>> sorted(g_EipSamples.begin(), g_EipSamples.end());
            std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.second > b.second; });

            for (size_t i = 0; i < sorted.size() && i < 25; ++i) {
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
