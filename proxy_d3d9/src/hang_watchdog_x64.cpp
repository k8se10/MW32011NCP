// hang_watchdog_x64.cpp -- 2026-12-07, known_issues_x64.md issue #9.
//
// Issue #9 is a real, pre-existing freeze during long play: the log ends with
// the process doing no work while our own background thread keeps ticking (a
// deadlock signature, not a crash). A static audit of every lock and blocking
// wait in this project's own code (2026-12-07) found no path by which our
// hooks can deadlock: no lock-order cycle, no self re-entry into a
// non-recursive lock, and no unbounded wait. What's left is the engine's own
// threads waiting on each other, and static analysis can't tell WHICH wait
// without the thread stacks at the moment of the freeze.
//
// This watchdog captures exactly that, automatically: Hook_ComFrameBodyX64
// (dvar_write_x64.cpp, the engine main thread's Com_Frame body, once per frame
// in menus and gameplay alike) bumps a heartbeat. A dedicated thread checks it
// every second; if the main thread has not completed a frame for
// kHangThresholdMs, it writes ONE small dump per session -- thread
// stacks/contexts, handle data (what each wait is on) and module data
// segments (the engine's globals) -- WITHOUT private heap memory, so it stays
// tens of MB rather than the ~10 GB a full-memory dump reached. Offline,
// static .dmp reading (mcp-windbg) is the approved way to read it; nothing
// here attaches a debugger or resumes anything.
//
// SP only: the heartbeat source (the Com_Frame-body hook) is SP-only.
// Inert under a debugger (a breakpoint would look like a hang).

#include <windows.h>
#include <dbghelp.h>
#include <cstdio>

#pragma comment(lib, "dbghelp.lib")

extern void LogFromController(const char* msg);

namespace {

constexpr DWORD kHangThresholdMs = 6000; // 2026-12-08: a 20 s threshold missed a live freeze the player
    // closed after ~10 s (issue #27). A long level load may also cross 6 s; that costs one of the
    // per-session dumps below, nothing else.
constexpr LONG kMaxDumpsPerSession = 3;
constexpr DWORD kCheckIntervalMs = 1000;

volatile LONG g_mainFrameCount = 0;
volatile LONG g_dumpsWritten = 0;

bool WriteHangDump(char* outPath, size_t outPathSize)
{
    char path[MAX_PATH];
    GetModuleFileNameA(nullptr, path, MAX_PATH); // the game exe's own folder, beside proxy_d3d9.log
    char* lastSlash = strrchr(path, '\\');
    if (lastSlash) *(lastSlash + 1) = '\0';
    SYSTEMTIME st;
    GetLocalTime(&st);
    char name[64];
    sprintf_s(name, "hangdump_%04d%02d%02d_%02d%02d%02d.dmp",
              st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    strcat_s(path, name);
    strcpy_s(outPath, outPathSize, path);

    // Most informative first, falling back the same way TriggerSelfMemoryDumpX64
    // does (its 2026-09-26 finding: some flag combos fail with
    // ERROR_INVALID_PARAMETER in certain render states). Fresh handle per tier.
    const MINIDUMP_TYPE kTiers[] = {
        static_cast<MINIDUMP_TYPE>(MiniDumpWithDataSegs | MiniDumpWithHandleData | MiniDumpWithThreadInfo |
                                   MiniDumpWithUnloadedModules),
        static_cast<MINIDUMP_TYPE>(MiniDumpWithDataSegs | MiniDumpWithThreadInfo),
        MiniDumpNormal,
    };
    for (MINIDUMP_TYPE type : kTiers) {
        HANDLE f = CreateFileA(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) return false;
        BOOL ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), f, type, nullptr, nullptr, nullptr);
        CloseHandle(f);
        if (ok) return true;
    }
    DeleteFileA(path);
    return false;
}

DWORD WINAPI HangWatchdogThreadProc(LPVOID)
{
    LONG lastCount = g_mainFrameCount;
    DWORD lastChangeMs = GetTickCount();
    bool sawFirstFrame = false;
    bool dumpedThisStall = false; // one dump per freeze; re-armed when frames resume
    for (;;) {
        Sleep(kCheckIntervalMs);
        const LONG now = g_mainFrameCount;
        const DWORD tick = GetTickCount();
        if (now != lastCount) {
            lastCount = now;
            lastChangeMs = tick;
            sawFirstFrame = true;
            dumpedThisStall = false;
            continue;
        }
        if (!sawFirstFrame || dumpedThisStall || g_dumpsWritten >= kMaxDumpsPerSession || IsDebuggerPresent()) continue;
        const DWORD stalledMs = tick - lastChangeMs;
        if (stalledMs < kHangThresholdMs) continue;

        dumpedThisStall = true;
        InterlockedIncrement(&g_dumpsWritten);
        char buf[512];
        sprintf_s(buf, "[hang-watchdog] engine main thread has not finished a frame for %lu ms (frame %ld) -- "
                  "writing a thread-stack dump for issue #9", stalledMs, now);
        LogFromController(buf);
        char path[MAX_PATH] = {};
        const bool ok = WriteHangDump(path, sizeof(path));
        sprintf_s(buf, ok ? "[hang-watchdog] wrote %s -- if the game is frozen, please keep this file for the bug report"
                          : "[hang-watchdog] MiniDumpWriteDump failed at every tier (%s)", path);
        LogFromController(buf);
    }
}

} // namespace

// Called once per engine main-thread frame (Hook_ComFrameBodyX64). Lock-free.
void HangWatchdog_MainFrameTickX64()
{
    InterlockedIncrement(&g_mainFrameCount);
}

void StartHangWatchdogX64()
{
    static bool started = false;
    if (started) return;
    started = true;
    if (!CreateThread(nullptr, 0, HangWatchdogThreadProc, nullptr, 0, nullptr)) {
        LogFromController("[hang-watchdog] CreateThread failed -- no automatic hang dump this session");
        return;
    }
    char buf[160];
    sprintf_s(buf, "[hang-watchdog] armed: a thread-stack dump if the engine main thread stalls for %lu s "
              "(one per freeze, up to %ld per session)", kHangThresholdMs / 1000, kMaxDumpsPerSession);
    LogFromController(buf);
}
