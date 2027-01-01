// netcode_fixes.cpp -- see netcode_fixes.h. Calls each individual fix installer
// for the game that is running. Each installer still looks for its own target by
// signature and does nothing (with a log line) if that is not there, so a game
// executable with another name gets all of them, as before.
//
// Since 2027-01-01 the Multiplayer fixes are not even looked for in iw5sp.exe,
// where they cannot be: six "FAILED: 0 matches" in every healthy log of Campaign
// and Survival were taken for the reason whenever something else went wrong.
// Only iw5sp.exe by its exact name skips anything; whenever there is a doubt
// everything is tried.

#include "netcode_fixes.h"

#include <windows.h>
#include <cstring>

namespace {

bool IsSinglePlayerExe()
{
    char path[MAX_PATH] = {};
    const DWORD n = GetModuleFileNameA(nullptr, path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return false;
    const char* slash = strrchr(path, '\\');
    return _stricmp(slash ? slash + 1 : path, "iw5sp.exe") == 0;
}

} // namespace

void InstallNetcodeFixes(const FixHostServices& host)
{
    host.Log("[nsp] Installing netcode security fixes...");
    InstallP2PFix(host);                          // Finding 1 (iw5sp.exe)
    if (IsSinglePlayerExe()) {
        host.Log("[nsp] Campaign/Special Ops/Survival: the Multiplayer fixes and the firewall are not needed here.");
    } else {
        InstallMatchdatadoneAndMemberjoinFix(host);    // Findings 2+3+4 (iw5mp.exe)
        InstallNetFirewall(host);                      // rate limits on connection requests (iw5mp.exe)
    }
    host.Log("[nsp] Netcode security fix installation pass complete.");
}
