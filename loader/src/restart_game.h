// Closes the game and opens it again, after an update or a new add-on. Used by the loader and by the mod.
// The new game is started first and waits for this one to be gone (WaitForPrevious, first thing in the loader's DllMain,
// before any file is touched), so no other program is needed and Steam goes on seeing the same game.
#pragma once
#include <windows.h>
#include <cstdio>
#include <cwchar>
#include <string>

namespace restart_game {

constexpr const wchar_t* kFlag = L"-ncpafter=";

inline void WaitForPrevious()
{
    const wchar_t* at = wcsstr(GetCommandLineW(), kFlag);
    if (!at) return;
    const DWORD pid = wcstoul(at + wcslen(kFlag), nullptr, 10);
    const HANDLE old = pid && pid != GetCurrentProcessId() ? OpenProcess(SYNCHRONIZE, FALSE, pid) : nullptr;
    if (!old) return; // gone already
    WaitForSingleObject(old, 60000);
    CloseHandle(old);
    Sleep(500); // (Steam and the audio device let go a moment later)
}

inline BOOL CALLBACK FindOwn(HWND w, LPARAM p)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid != GetCurrentProcessId() || !IsWindowVisible(w) || GetWindow(w, GW_OWNER)) return TRUE;
    *reinterpret_cast<HWND*>(p) = w;
    return FALSE;
}

// Returns false when the new game could not be started: this one then stays open. Otherwise it does not return.
inline bool Now(void (*log)(const char*))
{
    wchar_t exe[2048], dir[2048];
    if (!GetModuleFileNameW(nullptr, exe, 2048) || !GetCurrentDirectoryW(2048, dir)) return false;
    std::wstring line = GetCommandLineW();
    for (size_t i; (i = line.find(kFlag)) != std::wstring::npos;) { // (restarted before)
        size_t e = i + wcslen(kFlag);
        while (e < line.size() && line[e] >= L'0' && line[e] <= L'9') ++e;
        line.erase(i ? i - 1 : 0, e - (i ? i - 1 : 0));
    }
    line += L" " + std::wstring(kFlag) + std::to_wstring(GetCurrentProcessId());
    STARTUPINFOW si{ sizeof(si) };
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(exe, &line[0], nullptr, nullptr, FALSE, 0, nullptr, dir, &si, &pi)) {
        char b[80];
        sprintf_s(b, "[restart] the game could not be started again (%lu)", GetLastError());
        log(b);
        return false;
    }
    AllowSetForegroundWindow(pi.dwProcessId);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    log("[restart] closing; the new game waits for this one to be gone");
    HWND w = nullptr;
    EnumWindows(&FindOwn, reinterpret_cast<LPARAM>(&w));
    if (w) PostMessageW(w, WM_CLOSE, 0, 0); // its own way out, which saves its settings
    Sleep(8000);
    log("[restart] it did not close by itself: ended");
    TerminateProcess(GetCurrentProcess(), 0);
    return true;
}

} // namespace restart_game
