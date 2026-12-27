// Two copies of the game on one PC, for testing with a second player. Off unless the game is
// started with one of these on its command line:
//   -ncp1  the copy for keyboard and mouse: it leaves the controller alone, whatever its settings say
//   -ncp2  the copy for the controller, a guest: settings of its own (mw3ncp_second.ini, a copy of the player's when
//          there is none yet) and logs of its own, and it never installs updates. As on the consoles it plays on a
//          copy of the main save, which is deleted when it closes (second_copy_x64.cpp). It believes that its window
//          is always in front, and leaves the mouse alone, so the other copy can be played at the same time.
#pragma once
#include <windows.h>
#include <cstring>

namespace SecondCopy {

inline bool Has(const char* flag)
{
    const size_t n = strlen(flag);
    for (const char* p = GetCommandLineA(); (p = strstr(p, flag)) != nullptr; p += n)
        if (p[-1] == ' ' && (p[n] == 0 || p[n] == ' ')) return true; // (never at the very start: the program's name is there)
    return false;
}
inline bool KeyboardOnly() { static const bool on = Has("-ncp1"); return on; }
inline bool IsSecond() { static const bool on = Has("-ncp2"); return on; }

// Single-player binary only. False: the save could not be set aside, so this copy must not run (why: for the player).
bool BeginGuest(const char** why);
void EndGuest(); // deletes the copied save
void InstallAlwaysInFront(HWND (*gameWindow)());

} // namespace SecondCopy
