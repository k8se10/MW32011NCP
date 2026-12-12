// netcode_fixes.h -- the shared entry point + host-services abstraction every
// individual fix module builds on. This exact interface is what lets each fix
// module's .cpp file compile unmodified into BOTH NSP's own standalone proxy DLL
// (this build) and a future MW32011NCP-plugin build (tools/ncp_plugin_netcode_fixes/,
// a separate task) -- the standalone dllmain.cpp populates FixHostServices with thin
// wrappers around raw MinHook/GetModuleHandleA; the NCP plugin populates it directly
// from the MW3NCP_PluginAPI* the host hands it (the shapes already match closely by
// design). Neither target's fix-module .cpp files should ever call MinHook or
// GetModuleHandle directly -- always go through this struct.

#pragma once

// NSP's own release version, independent of MW32011NCP's own `-x64` versioning
// (added 2026-12-12, direct instruction: "add nsp to have its own independent
// versioning just version 1/2/3/ etc"). NSP ships three ways (standalone DLL,
// NCP plugin, manually-placed plugin -- see netcode_fixes.h's own header
// comment above and security/README.md's "Relationship to MW32011NCP"
// section) but all three build from this exact shared source, so one version
// number here covers every distribution shape at once. Plain integers, no
// architecture suffix (NSP has never shipped an x86 build and isn't exposed
// to the x86/x64 recompile break NCP's own versioning works around) and no
// semver (there is exactly one component here -- the fix set -- so "how many
// times has the fix set changed" is the only axis that matters). Bump this,
// and add a matching `## vN` heading to security/PATCHNOTES.md's own
// Unreleased section, every time a new finding is fixed or an existing fix
// changes behavior -- same "update in the same pass" discipline as NCP's own
// kModVersionString (CLAUDE.md's "Keeping this file current" section).
constexpr const char* kNspVersionString = "v2";

struct FixHostServices {
    // Thin wrapper around MH_CreateHook+MH_EnableHook (standalone) or
    // MW3NCP_PluginAPI::InstallHook (plugin). Returns 1 on success, 0 on failure.
    int (*InstallHook)(void* target, void* detour, void** outOriginal);

    // The game process's own main module base address.
    void* (*GetGameModuleBase)(void);

    // Shared logging -- writes to this build's own log file (standalone) or the
    // host's log (plugin).
    void (*Log)(const char* msg);

    // Optional (null in the standalone build): called when a protection actually acts, so a host that has a
    // plugin bus can tell other plugins and the player. kind is a NspSecurityEvent value; the meaning of
    // a/b depends on the kind (see plugin_api/include/mw3ncp_nsp_events.h in the main repo). Called on the
    // game's own threads, so it must be cheap and never block.
    void (*OnSecurityEvent)(int kind, int a, int b, int enforced) = nullptr;
};

// Same numbers as MW3NCP_NspEventKind in the main repo's plugin_api; the plugin adapter static_asserts it.
enum NspSecurityEvent {
    kNspEvP2pClamp = 1,
    kNspEvMatchdatadoneClamp = 2,
    kNspEvMemberjoinClamp = 3,
    kNspEvFragmentBlocked = 4,
    kNspEvUnscopedBound = 5,
    kNspEvFirewallOverLimit = 6,
};

inline void ReportSecurityEvent(const FixHostServices& host, int kind, int a, int b, int enforced)
{
    if (host.OnSecurityEvent) host.OnSecurityEvent(kind, a, b, enforced);
}

// Installs every confirmed, implemented fix. Safe to call once, early (this
// project's fixes don't touch rendering, so there's no need to wait for a D3D9
// device the way MW32011NCP's own rendering/input hooks do -- call this as soon as
// `host.GetGameModuleBase()` will return a valid, fully-loaded module, i.e.
// DLL_PROCESS_ATTACH is fine).
//
// CORRECTED 2026-09-05, live-observed on this pipeline's actual first live
// execution: DLL_PROCESS_ATTACH being fine for the SIGNATURE SCAN (the module
// is always fully mapped by then) does NOT mean every fix's OWN dependencies
// are ready that early. Finding 1's fix additionally depends on the game's
// own Steamworks init (SteamNetworking() returning a real interface), which
// runs later in the game's own startup than DllMain -- p2p_fix.cpp now
// retries on a background thread rather than assuming this call happens late
// enough. Call this function itself early is still correct; just don't
// assume every fix inside it can finish resolving synchronously.
void InstallNetcodeFixes(const FixHostServices& host);

// Individual fix installers -- each resolves its own target address(es) via the
// shared signature scanner against host.GetGameModuleBase(), installs its own
// hook(s) via host.InstallHook, and logs via host.Log. Declared here so
// InstallNetcodeFixes (in netcode_fixes.cpp) can call all of them; defined in their
// own respective .cpp files (one per finding, matching this project's own
// "document every last detail" per-issue structure).
void InstallP2PFix(const FixHostServices& host);              // Finding 1: iw5sp.exe Steamworks P2P receive-path overflow
// Findings 2, 3, AND 4: iw5mp.exe, all share ONE hook on the same underlying
// copy primitive (MinHook only allows one hook per target address), so they
// live in one installer/one .cpp file -- see that file's own header comment for
// the full per-finding root cause and fix design, including Finding 4's own
// second hook (a buffer-resolve function, NOT the shared copy primitive).
void InstallMatchdatadoneAndMemberjoinFix(const FixHostServices& host);
void InstallNetFirewall(const FixHostServices& host);         // iw5mp.exe connection-request rate limits (firewall.cpp)
