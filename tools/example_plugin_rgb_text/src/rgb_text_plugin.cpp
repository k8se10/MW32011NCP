// RGB Text -- MW32011NCP example/dev-test plugin (2026-08-25).
//
// A minimal, real, working plugin: reuses this mod's own already-built rainbow
// hue-cycle math (see proxy_d3d9's overlay_hud.cpp, OverlayAnimStyle::Rainbow) to
// smoothly color-cycle EVERY piece of text and controller-glyph icon this mod
// renders anywhere -- gameplay hints, menu corner hints, the highlighted-item
// glyph, the custom Options screen's own text, every real button-prompt icon.
//
// This is also this project's own live-verification vehicle for the plugin API
// itself (proxy_d3d9/src/mw3ncp_plugin_api.h/plugin_loader.cpp) -- proof the
// loader, the version check, and the SetTextGlyphColorOverride extension point
// all work end-to-end against the real running game, not just code that compiles.
//
// NOT shipped as part of the main mod's own release packaging -- see
// PLUGIN_API.md. Build this project, copy the resulting .dll into a "plugins"
// folder next to the deployed d3d9.dll, and set [Plugins] Enabled=1 in
// mw3ncp_config.ini to use it.

#include <windows.h>
#include <cmath>
#include <cstring>
#include "../../../plugin_api/include/mw3ncp_plugin_api.h"
#include "../../../plugin_api/include/mw3ncp_core_api.h"
#include "../../../plugin_api/include/mw3ncp_nsp_events.h"

namespace {

const MW3NCP_PluginAPI* g_api = nullptr;
const MW3NCP_CoreAPI* g_core = nullptr;

// Set by the security plugin's events (see below): until this tick count passes, every piece of text pulses
// red instead of cycling colors. A hostile packet that was actually blocked is the only thing that sets it.
volatile ULONGLONG g_alertUntilMs = 0;

// Identical math to overlay_hud.cpp's own ComputeQuadColors (OverlayAnimStyle::
// Rainbow case) -- duplicated rather than shared, since a plugin is a separate DLL
// and can't reach into the host's own internal (non-exported) functions. Kept in
// sync by eye; if the host's own cycle timing/shape ever changes, this plugin's
// own copy won't automatically follow, which is fine -- this is an independent,
// separately-built plugin, not part of the host's own compiled unit.
DWORD ComputeRainbowArgb(DWORD elapsedMs)
{
    float hue = fmodf(static_cast<float>(elapsedMs) / 2400.0f, 1.0f) * 6.0f; // ~2.4s per cycle
    int seg = static_cast<int>(hue);
    float frac = hue - static_cast<float>(seg);
    BYTE r, g, b;
    switch (seg) {
        case 0:  r = 255; g = static_cast<BYTE>(frac * 255.0f); b = 0; break;
        case 1:  r = static_cast<BYTE>((1.0f - frac) * 255.0f); g = 255; b = 0; break;
        case 2:  r = 0; g = 255; b = static_cast<BYTE>(frac * 255.0f); break;
        case 3:  r = 0; g = static_cast<BYTE>((1.0f - frac) * 255.0f); b = 255; break;
        case 4:  r = static_cast<BYTE>(frac * 255.0f); g = 0; b = 255; break;
        default: r = 255; g = 0; b = static_cast<BYTE>((1.0f - frac) * 255.0f); break;
    }
    return 0xFF000000u | (static_cast<DWORD>(r) << 16) | (static_cast<DWORD>(g) << 8) | b;
}

// The color-override callback the host calls once per text/glyph draw. Ignores
// defaultColorArgb entirely (this plugin always overrides, unconditionally) --
// a more selective plugin could inspect/blend with it instead.
extern "C" unsigned long RgbTextColorOverride(unsigned long /*defaultColorArgb*/)
{
    const ULONGLONG now = GetTickCount64();
    if (now < g_alertUntilMs) {
        // Security alert: red, pulsing about twice a second.
        const float pulse = 0.55f + 0.45f * sinf(static_cast<float>(now % 1000) * 6.2831853f / 500.0f);
        const BYTE r = static_cast<BYTE>(255.0f * pulse);
        return 0xFF000000u | (static_cast<DWORD>(r) << 16);
    }
    return ComputeRainbowArgb(GetTickCount());
}

// The security plugin published "a protection just acted". Only enforced events count, and only from the real
// security plugin (the sender is its module file name).
void OnSecurityEvent(const char*, const void* data, unsigned int size, const char* sender)
{
    if (!data || size < sizeof(MW3NCP_NspEvent) || !sender || _stricmp(sender, "mw32011nsp_security.dll") != 0) return;
    if (!static_cast<const MW3NCP_NspEvent*>(data)->enforced) return;
    g_alertUntilMs = GetTickCount64() + 4000;
}

} // namespace

extern "C" __declspec(dllexport) int MW3NCP_PluginInit(const MW3NCP_PluginAPI* api)
{
    if (!api || api->apiVersion < 1u) {
        return 0; // reject -- host is older than this plugin expects, or null
    }
    g_api = api;
    g_api->Log("[rgb-text] plugin initialized, registering text/glyph color override");
    g_api->SetTextGlyphColorOverride(&RgbTextColorOverride);

    // Optional: when the main mod's plugin bus is there, turn the text red for a few seconds whenever the
    // security plugin blocks something. Without the bus (or without the security plugin) it simply never fires.
    if (api->apiVersion >= 2u && api->GetCoreApi) g_core = api->GetCoreApi();
    if (g_core && g_core->coreApiVersion >= 2u && g_core->PluginMessageSubscribe(MW3NCP_TOPIC_NSP_EVENT, &OnSecurityEvent)) {
        g_api->Log("[rgb-text] listening for security events on the plugin bus (text turns red when a packet is blocked)");
    } else {
        g_core = nullptr;
    }
    return 1;
}

extern "C" __declspec(dllexport) void MW3NCP_PluginShutdown()
{
    if (g_api) {
        g_api->SetTextGlyphColorOverride(nullptr);
        if (g_core) g_core->PluginMessageUnsubscribe(MW3NCP_TOPIC_NSP_EVENT, &OnSecurityEvent);
        g_api->Log("[rgb-text] plugin shutting down, override cleared");
    }
}

BOOL APIENTRY DllMain(HMODULE, DWORD, LPVOID)
{
    return TRUE; // all real work happens in MW3NCP_PluginInit/Shutdown above
}
