// plugin_main.cpp -- the MW32011NCP-plugin variant of NSP's own netcode security
// fixes. Builds to "mw32011nsp_security.dll" -- this exact filename is what NCP's
// own "greenlit" trusted-plugin allowlist (plugin_loader.cpp) looks for, so it can
// load automatically without requiring [Plugins] Enabled=1 the way an ordinary
// third-party plugin does. See PLUGIN_API.md (in the MW32011NCP repo) for the full
// design and its real caveat (filename matching isn't cryptographic).
//
// This file is a thin adapter, nothing more: it exports the two functions NCP's
// plugin loader requires (MW3NCP_PluginInit/MW3NCP_PluginShutdown), and populates
// the SAME FixHostServices struct the standalone proxy_d3d9 build populates (see
// ../../proxy_d3d9/src/netcode_fixes.h) directly from the MW3NCP_PluginAPI* the
// host hands us -- the shapes already match closely by design, so there's no
// translation logic to get wrong here. Every actual fix (signature scanning, hook
// detours, bounds-check logic) lives in the SAME .cpp files the standalone build
// compiles (referenced directly from ../../proxy_d3d9/src/ in this project's own
// .vcxproj, not copied) -- one implementation, two build targets, exactly as
// planned.

#include <windows.h>
// The main repo's current API headers (the local mw3ncp_plugin_api.h next to this file is the old v1 copy).
#include "../../../plugin_api/include/mw3ncp_plugin_api.h"
#include "../../../plugin_api/include/mw3ncp_core_api.h"
#include "../../../plugin_api/include/mw3ncp_nsp_events.h"
#include "../../proxy_d3d9/src/netcode_fixes.h"

static_assert(kNspEvP2pClamp == MW3NCP_NSP_P2P_CLAMP && kNspEvMatchdatadoneClamp == MW3NCP_NSP_MATCHDATADONE_CLAMP &&
              kNspEvMemberjoinClamp == MW3NCP_NSP_MEMBERJOIN_CLAMP && kNspEvFragmentBlocked == MW3NCP_NSP_FRAGMENT_BLOCKED &&
              kNspEvUnscopedBound == MW3NCP_NSP_UNSCOPED_BOUND && kNspEvFirewallOverLimit == MW3NCP_NSP_FIREWALL_OVER_LIMIT,
              "NSP event kinds must match the shared plugin_api header");

namespace {

const MW3NCP_PluginAPI* g_hostApi = nullptr;

// Optional link to the main mod's plugin bus. Null when the main mod is not installed (NSP works the same
// either way), or when the host is too old to have a Core API.
const MW3NCP_CoreAPI* g_core = nullptr;
volatile LONG g_eventCounts[MW3NCP_NSP_KIND_COUNT] = {};
volatile LONG g_enforcedCounts[MW3NCP_NSP_KIND_COUNT] = {};
volatile LONG64 g_lastPublishMs[MW3NCP_NSP_KIND_COUNT] = {};

// A flood can raise this thousands of times a second, so the counts are exact (interlocked) but the bus only
// sees at most one event per kind every 500 ms. Never blocks, never allocates.
void OnSecurityEvent(int kind, int a, int b, int enforced)
{
    if (kind <= 0 || kind >= MW3NCP_NSP_KIND_COUNT) return;
    const unsigned int total = static_cast<unsigned int>(InterlockedIncrement(&g_eventCounts[kind]));
    if (enforced) InterlockedIncrement(&g_enforcedCounts[kind]);
    if (!g_core) return;

    const LONG64 now = static_cast<LONG64>(GetTickCount64());
    const LONG64 last = g_lastPublishMs[kind];
    if (now - last < 500) return;
    if (InterlockedCompareExchange64(&g_lastPublishMs[kind], now, last) != last) return; // another thread took it

    MW3NCP_NspEvent ev{};
    ev.structSize = sizeof(ev);
    ev.kind = static_cast<unsigned int>(kind);
    ev.a = a;
    ev.b = b;
    ev.enforced = enforced ? 1u : 0u;
    ev.totalOfKind = total;
    g_core->PluginMessagePublish(MW3NCP_TOPIC_NSP_EVENT, &ev, sizeof(ev));

    MW3NCP_NspStats st{};
    st.structSize = sizeof(st);
    for (int k = 1; k < MW3NCP_NSP_KIND_COUNT; ++k) {
        st.counts[k] = static_cast<unsigned int>(g_eventCounts[k]);
        st.enforcedCounts[k] = static_cast<unsigned int>(g_enforcedCounts[k]);
    }
    g_core->SharedBlobSet(MW3NCP_BLOB_NSP_STATS, &st, sizeof(st));
}

// Adapts MW3NCP_PluginAPI::InstallHook's own signature (int(*)(void*,void*,void**))
// to FixHostServices::InstallHook -- they're already identical, this indirection
// exists only so FixHostServices stores a plain function pointer, not a bound
// method on g_hostApi, keeping the fix modules themselves host-agnostic.
int InstallHookAdapter(void* target, void* detour, void** outOriginal)
{
    return g_hostApi->InstallHook(target, detour, outOriginal);
}

void* GetGameModuleBaseAdapter()
{
    return g_hostApi->GetGameModuleBase();
}

} // namespace

// Genuine GLOBAL (not anonymous-namespace) function, deliberately -- signature_scan.cpp
// (compiled directly into this project from ../../proxy_d3d9/src/, the exact same
// translation unit the standalone build uses) declares `extern void Log(const char*);`
// expecting this exact free-function symbol to exist wherever it's linked, matching
// the standalone build's own dllmain.cpp. Without this, the plugin target fails to
// link with an unresolved external symbol -- this is that same symbol, just forwarding
// to the host's own logging instead of a local log file.
void Log(const char* msg)
{
    if (g_hostApi) g_hostApi->Log(msg);
}

extern "C" __declspec(dllexport) int MW3NCP_PluginInit(const MW3NCP_PluginAPI* api)
{
    if (!api || api->apiVersion < 1u) return 0;
    g_hostApi = api;
    // GetCoreApi exists from host API 2 on; the Core API itself is NULL if the main mod is not installed.
    if (api->apiVersion >= 2u && api->GetCoreApi) g_core = api->GetCoreApi();
    if (g_core && g_core->coreApiVersion < 2u) g_core = nullptr; // no message bus before Core API 2

    api->Log("[nsp-plugin] MW32011NSP security-fix plugin initializing...");

    FixHostServices host;
    host.InstallHook = &InstallHookAdapter;
    host.GetGameModuleBase = &GetGameModuleBaseAdapter;
    host.Log = &Log;
    host.OnSecurityEvent = &OnSecurityEvent;
    InstallNetcodeFixes(host);
    if (g_core) api->Log("[nsp-plugin] main mod found: security events are published on the plugin bus (topic nsp.event, blob nsp.stats).");

    return 1;
}

extern "C" __declspec(dllexport) void MW3NCP_PluginShutdown(void)
{
    if (g_hostApi) g_hostApi->Log("[nsp-plugin] MW32011NSP security-fix plugin shutting down.");
    g_core = nullptr;
    g_hostApi = nullptr;
}
