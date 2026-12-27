// Loads vi-miku-fx.asi the way VISE does, sends it a performance and puts its canvases together. Usage: test_host <asi> <out>
#define _CRT_SECURE_NO_WARNINGS
#define NOMINMAX
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include "sdk/vise.h"
struct Canvas { uint32_t w, h; std::vector<uint8_t> p; };
static std::map<uint32_t, Canvas> canvases;
static vise_event_fn on_event; static vise_hud_fn on_hud;
static int answers, bad, draws, uploads;
static std::vector<uint8_t> screen(1920 * 1080 * 4);
static void VISE_CALL Log(void*, vise_log_level_t, vise_str_view_t t) { printf("log: %.*s\n", (int)t.len, t.data); }
static vise_status_t VISE_CALL Sub(void*, vise_str_view_t n, vise_event_fn f, void*, vise_handle_t* h) { printf("listens to %.*s\n", (int)n.len, n.data); on_event = f; h->id = 1; return VISE_OK; }
static vise_status_t VISE_CALL Unsub(void*, vise_handle_t) { on_event = nullptr; return VISE_OK; }
static vise_status_t VISE_CALL Emit(void*, vise_str_view_t n, vise_str_view_t t, uint32_t) { if (!answers++) printf("answers %.*s %.*s\n", (int)n.len, n.data, (int)t.len, t.data); return VISE_OK; }
static vise_status_t VISE_CALL Hud(void*, vise_hud_fn f, void*, vise_handle_t* h) { on_hud = f; h->id = 2; return VISE_OK; }
static vise_status_t VISE_CALL Unhud(void*, vise_handle_t) { on_hud = nullptr; return VISE_OK; }
static uint32_t VISE_CALL Create(void*, uint32_t w, uint32_t h) { static uint32_t id; if (w > 1024 || h > 1024 || canvases.size() >= 16) ++bad; canvases[++id] = { w, h, std::vector<uint8_t>(size_t(w) * h * 4) }; return id; }
static int32_t VISE_CALL Update(void*, uint32_t id, const uint8_t* p, size_t n, uint32_t stride) { auto& c = canvases[id]; if (n != c.p.size() || stride != c.w * 4) { ++bad; return 0; } memcpy(c.p.data(), p, n); ++uploads; return 1; }
static int32_t VISE_CALL DrawIt(void*, uint32_t id, float x, float y, float w, float h, float, float, float, float)
{
    auto& c = canvases[id]; ++draws;
    if (fabsf(w - c.w) > 0.01f || fabsf(h - c.h) > 0.01f) ++bad;
    for (int j = 0; j < (int)c.h; ++j) for (int i = 0; i < (int)c.w; ++i) { const int X = i + (int)lroundf(x), Y = j + (int)lroundf(y); if (X >= 0 && Y >= 0 && X < 1920 && Y < 1080) memcpy(&screen[(size_t(Y) * 1920 + X) * 4], &c.p[(size_t(j) * c.w + i) * 4], 4); }
    return 1;
}
static void VISE_CALL Destroy(void*, uint32_t id) { canvases.erase(id); }
int main(int, char** v)
{
    const HMODULE m = LoadLibraryA(v[1]);
    if (!m) { printf("does not load: %lu\n", GetLastError()); return 1; }
    const auto init = reinterpret_cast<vise_status_t(VISE_CALL*)(const vise_host_api_v1*, vise_plugin_info_v1*)>(GetProcAddress(m, "vise_plugin_init"));
    const auto stop = reinterpret_cast<void(VISE_CALL*)(const vise_host_api_v1*)>(GetProcAddress(m, "vise_plugin_shutdown"));
    vise_host_api_v1 host{}; host.size = sizeof(host); host.abi_major = VISE_ABI_MAJOR; host.abi_minor = VISE_ABI_MINOR;
    host.log = Log; host.subscribe_event = Sub; host.unsubscribe_event = Unsub; host.emit_event = Emit; host.register_hud = Hud; host.unregister_hud = Unhud;
    vise_plugin_info_v1 info{};
    printf("init %d, %.*s\n", (int)init(&host, &info), (int)info.name.len, info.name.data);
    vise_draw_api_v1 d{}; d.size = sizeof(d); d.viewport_width = 1920; d.viewport_height = 1080;
    d.create_canvas = Create; d.update_canvas = Update; d.draw_canvas = DrawIt; d.destroy_canvas = Destroy;
    LARGE_INTEGER f, a, b; QueryPerformanceFrequency(&f); double worst = 0, total = 0;
    char text[1024];
    for (int i = 0; i < 90; ++i) {
        const float t = 6.0f + i / 60.0f;
        const int n = snprintf(text, sizeof(text), "{\"v\":[1,0,0,0,0,1,0,1,0,0,0,0,0.647,1.15,%f,0,0,150,-40,0,150,10,1,1,0,1,%f,900,10,160,12,0.8,0.6,0,0,0,0,0,0,1,0,0,0,0,1,0,1,0,0,0,0,3.9,315000]}", t, t - 5.4f);
        on_event(nullptr, { "vi_emotes:miku", 14 }, { text, (size_t)n });
        std::fill(screen.begin(), screen.end(), uint8_t(0));
        QueryPerformanceCounter(&a); on_hud(nullptr, &d); QueryPerformanceCounter(&b);
        const double ms = (b.QuadPart - a.QuadPart) * 1000.0 / f.QuadPart; total += ms; if (i > 5 && ms > worst) worst = ms;
        Sleep(16);
    }
    printf("%d answers, %d uploads, %d draws, %zu canvases, %d wrong; %.1f ms a frame here (this test copies too), worst %.1f\n", answers, uploads, draws, canvases.size(), bad, total / 90, worst);
    FILE* o = fopen(v[2], "wb"); fwrite(screen.data(), 1, screen.size(), o); fclose(o);
    const char* junk[] = { "", "{}", "{\"v\":[1,2]}", "{\"v\":[nan,1]}" };
    for (const char* j : junk) on_event(nullptr, { "vi_emotes:miku", 14 }, { j, strlen(j) });
    Sleep(300); draws = 0; on_hud(nullptr, &d); printf("after it ends: %d draws\n", draws);
    stop(&host); printf("stopped cleanly\n"); FreeLibrary(m);
}
