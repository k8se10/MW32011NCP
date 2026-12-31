// What the engine says when it gives up goes into the log. It shows its errors in a window, or drops back to the menu with a
// message nobody can copy, and until now a player's log simply ended there. Two functions: Com_Error (back to the menu, or
// worse) and Sys_Error (the game ends). Several threads can run into the same error at once: each text is written once, with
// how often it came. Single player only, found by signature; nothing about what the engine does changes.
#include "signature_scan.h"
#if defined(_M_X64) || defined(_WIN64)

#include <windows.h>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "MinHook.h"

void LogFromController(const char* msg); // dllmain.cpp

namespace {

typedef void (*ComError_t)(int code, const char* format, ...);
typedef void (*SysError_t)(const char* format, ...);
ComError_t g_comError = nullptr;
SysError_t g_sysError = nullptr;

SRWLOCK g_lock = SRWLOCK_INIT;
char g_last[512] = "";
int g_times = 0;

void Say(const char* kind, int code, const char* text)
{
    char line[1200];
    AcquireSRWLockExclusive(&g_lock);
    const bool again = !strncmp(g_last, text, sizeof(g_last) - 1);
    g_times = again ? g_times + 1 : 1;
    if (!again) strncpy_s(g_last, text, _TRUNCATE);
    const int times = g_times;
    ReleaseSRWLockExclusive(&g_lock);
    if (times > 1 && times != 10 && times != 100 && times != 1000) return;
    if (times > 1) sprintf_s(line, "[engine-error] the same again, %d times by now", times);
    else sprintf_s(line, "[engine-error] %s (%d), thread %lu: %.900s", kind, code, GetCurrentThreadId(), text);
    LogFromController(line);
}

void Hook_ComError(int code, const char* format, ...)
{
    char text[4096];
    va_list a;
    va_start(a, format);
    _vsnprintf_s(text, _TRUNCATE, format ? format : "", a);
    va_end(a);
    Say("the engine stops what it is doing", code, text);
    g_comError(code, "%s", text);
}

void Hook_SysError(const char* format, ...)
{
    char text[4096];
    va_list a;
    va_start(a, format);
    _vsnprintf_s(text, _TRUNCATE, format ? format : "", a);
    va_end(a);
    Say("the engine ends the game", 0, text);
    g_sysError("%s", text);
}

template <typename T> bool Hook(const char* pattern, void* ours, T* real)
{
    const SigScan::Result r = SigScan::FindPatternInMainModule(pattern);
    if (!r.found) return false;
    void* at = reinterpret_cast<void*>(r.address);
    return MH_CreateHook(at, ours, reinterpret_cast<void**>(real)) == MH_OK && MH_EnableHook(at) == MH_OK;
}

} // namespace

void InstallEngineErrorLogX64()
{
    const bool com = Hook("48 89 54 24 10 4C 89 44 24 18 4C 89 4C 24 20 53 48 83 EC 40 8B D9 E8 ?? ?? ?? ?? 84 C0 74 15 E8 ?? ?? ?? ?? E8 ?? ?? ?? ?? 89 05",
                          reinterpret_cast<void*>(&Hook_ComError), &g_comError);
    const bool sys = Hook("48 89 4C 24 08 48 89 54 24 10 4C 89 44 24 18 4C 89 4C 24 20 B8 58 10 00 00 E8 ?? ?? ?? ?? 48 2B E0 B9 02 00 00 00",
                          reinterpret_cast<void*>(&Hook_SysError), &g_sysError);
    char line[120];
    sprintf_s(line, "[engine-error] the engine's errors go into this log: %s", com && sys ? "yes" : com || sys ? "only some of them" : "no, not found");
    LogFromController(line);
}

#endif
