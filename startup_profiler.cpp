#include "startup_profiler.h"
#include "MinHook.h"
#include <mmsystem.h>
#include <cstdio>
#include <cstdint>
#include <atomic>
#include <unordered_map>

#pragma comment(lib, "winmm.lib")

namespace {
    FILE* g_LogFile = nullptr;
    LARGE_INTEGER g_Freq{};
    LARGE_INTEGER g_StartTime{};
    std::atomic<bool> g_ProfilingActive{ false };
    DWORD g_MainThreadId = 0;

    // Function pointer typedefs
    typedef VOID(WINAPI* Sleep_t)(DWORD dwMilliseconds);
    typedef DWORD(WINAPI* timeGetTime_t)(void);
    typedef DWORD(WINAPI* GetTickCount_t)(void);
    typedef HANDLE(WINAPI* CreateFileW_t)(
        LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);

    Sleep_t fpOriginalSleep = nullptr;
    timeGetTime_t fpOriginalTimeGetTime = nullptr;
    GetTickCount_t fpOriginalGetTickCount = nullptr;
    CreateFileW_t fpOriginalCreateFileW = nullptr;

    // Track caller return addresses polling timers
    std::unordered_map<uintptr_t, uint32_t> g_TimerCallerCounts;
    CRITICAL_SECTION g_LogLock;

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

    // Hook 1: Detect intentional Sleep() delays on the main thread
    VOID WINAPI HookedSleep(DWORD dwMilliseconds) {
        if (g_ProfilingActive.load(std::memory_order_relaxed) &&
            GetCurrentThreadId() == g_MainThreadId &&
            dwMilliseconds >= 10) {
            uintptr_t caller = (uintptr_t)_ReturnAddress();
            LogEvent("Sleep(%u ms) called from 0x%08X", dwMilliseconds, caller);
        }
        fpOriginalSleep(dwMilliseconds);
    }

    // Hook 2: Track tight timer-polling loops (e.g., splash screen minimum timers)
    DWORD WINAPI HookedTimeGetTime(void) {
        if (g_ProfilingActive.load(std::memory_order_relaxed) &&
            GetCurrentThreadId() == g_MainThreadId) {
            uintptr_t caller = (uintptr_t)_ReturnAddress();
            // Only record calls coming from fm.exe address space
            if (caller >= 0x00400000 && caller <= 0x01900000) {
                EnterCriticalSection(&g_LogLock);
                g_TimerCallerCounts[caller]++;
                LeaveCriticalSection(&g_LogLock);
            }
        }
        return fpOriginalTimeGetTime();
    }

    // Hook 3: Catch intro video files (.bik, .avi, .wmv) and splash graphics
    HANDLE WINAPI HookedCreateFileW(
        LPCWSTR lpFileName, DWORD dwDesiredAccess, DWORD dwShareMode,
        LPSECURITY_ATTRIBUTES lpSecurityAttributes, DWORD dwCreationDisposition,
        DWORD dwFlagsAndAttributes, HANDLE hTemplateFile) {

        if (g_ProfilingActive.load(std::memory_order_relaxed) && lpFileName) {
            const wchar_t* ext = wcsrchr(lpFileName, L'.');
            if (ext && (_wcsicmp(ext, L".bik") == 0 ||
                        _wcsicmp(ext, L".avi") == 0 ||
                        _wcsicmp(ext, L".wmv") == 0)) {
                uintptr_t caller = (uintptr_t)_ReturnAddress();
                LogEvent("Video file opened: %ls (caller: 0x%08X)", lpFileName, caller);
            }
        }
        return fpOriginalCreateFileW(
            lpFileName, dwDesiredAccess, dwShareMode,
            lpSecurityAttributes, dwCreationDisposition,
            dwFlagsAndAttributes, hTemplateFile);
    }

    // Watchdog thread: monitors g_DbInitialized (0x0183FFEC) and stops profiling after startup
    DWORD WINAPI WatchdogThread(LPVOID) {
        volatile uint8_t* pDbInit = reinterpret_cast<volatile uint8_t*>(0x0183FFEC);
        bool loggedDbInit = false;

        while (g_ProfilingActive.load(std::memory_order_relaxed)) {
            if (!loggedDbInit && *pDbInit == 1) {
                loggedDbInit = true;
                LogEvent("MILESTONE: g_DbInitialized (0x0183FFEC) flipped to 1");
            }

            // Auto-stop after 25 seconds (covers launch -> main menu)
            if (GetElapsedMs() > 25000.0) {
                LogEvent("Auto-stopping startup profiler at 25s");
                StartupProfiler::Shutdown();
                break;
            }
            fpOriginalSleep(10);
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

        fopen_s(&g_LogFile, "fm07_startup.log", "w");
        g_ProfilingActive.store(true, std::memory_order_release);

        LogEvent("StartupProfiler initialized (MainThreadId=%u)", g_MainThreadId);

        MH_CreateHookApi(L"kernel32.dll", "Sleep", &HookedSleep, reinterpret_cast<LPVOID*>(&fpOriginalSleep));
        MH_CreateHookApi(L"winmm.dll", "timeGetTime", &HookedTimeGetTime, reinterpret_cast<LPVOID*>(&fpOriginalTimeGetTime));
        MH_CreateHookApi(L"kernel32.dll", "CreateFileW", &HookedCreateFileW, reinterpret_cast<LPVOID*>(&fpOriginalCreateFileW));

        MH_EnableHook(MH_ALL_HOOKS);

        HANDLE hThread = CreateThread(nullptr, 0, WatchdogThread, nullptr, 0, nullptr);
        if (hThread) CloseHandle(hThread);
    }

    void Shutdown() {
        if (!g_ProfilingActive.exchange(false, std::memory_order_acq_rel)) return;

        EnterCriticalSection(&g_LogLock);
        if (g_LogFile) {
            fprintf(g_LogFile, "\n--- Top timeGetTime() Callers in fm.exe ---\n");
            for (const auto& kv : g_TimerCallerCounts) {
                if (kv.second >= 5) {
                    fprintf(g_LogFile, "Caller 0x%08X : %u calls\n", kv.first, kv.second);
                }
            }
            fclose(g_LogFile);
            g_LogFile = nullptr;
        }
        LeaveCriticalSection(&g_LogLock);
    }
}
