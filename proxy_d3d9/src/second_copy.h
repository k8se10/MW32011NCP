// Two copies of the game on one PC, for testing with a second player. Off unless the game is
// started with one of these on its command line:
//   -ncp1  the copy for keyboard and mouse: it leaves the controller alone, whatever its settings say
//   -ncp2  the copy for the controller: settings of its own (mw3ncp_second.ini, a copy of the player's when there is
//          none yet) and logs of its own, and it never installs updates
// Neither copy needs its window in front: NCP reads the controller either way.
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

} // namespace SecondCopy
