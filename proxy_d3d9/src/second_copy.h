// Two copies of the game on one PC, for testing with a second player. Off unless the game is
// started with one of these on its command line:
//   -ncp1  the copy for keyboard and mouse: it leaves the controller alone, whatever its settings say
//   -ncp2  the copy for the controller, a guest: settings of its own (mw3ncp_second.ini, a copy of the player's when
//          there is none yet) and logs of its own, and it never installs updates. As on the consoles it plays on a
//          copy of the main save, which is deleted when it closes (second_copy_x64.cpp). It believes that its window
//          is always in front, so it goes on beside the other copy. Mouse and keyboard are its own while its window
//          really is in front (click it), and the other copy's while it isn't.
//   -ncp3 to -ncp16  more guests, for testing with many players: like -ncp2, but nobody sits at them. No controller, no
//          keyboard but what is sent to them, no notices, and small settings (mw3ncp_small.ini) shared by all of them.
#pragma once
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "ncp_version.h"

namespace SecondCopy {

inline bool Has(const char* flag)
{
    const size_t n = strlen(flag);
    for (const char* p = GetCommandLineA(); (p = strstr(p, flag)) != nullptr; p += n)
        if (p[-1] == ' ' && (p[n] == 0 || p[n] == ' ')) return true; // (never at the very start: the program's name is there)
    return false;
}
inline bool KeyboardOnly() { static const bool on = Has("-ncp1"); return on; }
inline int Number() // which copy this is: 2 to 16 for a guest, otherwise 1 (more than one guest: development builds only)
{
    static const int n = [] {
        char flag[12];
        for (int k = 2; k <= (kIsReleaseBuild ? 2 : 16); ++k) { sprintf_s(flag, "-ncp%d", k); if (Has(flag)) return k; }
        return 1;
    }();
    return n;
}
inline bool IsSecond() { return Number() >= 2; } // any guest
inline bool IsSmall() { return Number() >= 3; }  // one that nobody sits at
inline const char* Tag() // for the names of files of its own: "", "_second", "_copy3"...
{
    static char tag[12];
    if (!tag[0] && IsSecond()) { if (IsSmall()) sprintf_s(tag, "_copy%d", Number()); else strcpy_s(tag, "_second"); }
    return tag;
}

// Single-player binary only. False: the save could not be set aside, so this copy must not run (why: for the player).
bool BeginGuest(const char** why);
void EndGuest(); // deletes the copied save
void InstallAlwaysInFront(HWND (*gameWindow)());
bool MouseIsOurs(); // whichever copy's window is really in front has mouse and keyboard; the first copy is asked nothing

} // namespace SecondCopy
