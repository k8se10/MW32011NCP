// Fortnite & Classic RDR2 radial Emote Wheel HUD + zero-delay input controller for Kerosene Addon API 1.3.
#include "wheel_hud.hpp"
#include "emote_runtime.hpp"
#include "vi_natives.hpp"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <list>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace vi_wheel {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr int kSlots = 8;
constexpr size_t kMaxIconTextures = 200; // 19 base + 137 icons = 156 < Kerosene's 256 limit -> zero evictions!

// Controls suppressed during post-close release grace (buttons/weapon-wheel ONLY — NEVER camera or movement!)
constexpr uint32_t kWheelGraceBlock[] = {
    0xAC4BD4F1u, // weapon wheel (L1/LB hold)
    0x9469BE68u, // draw / holster weapon (L1/LB tap)
    0xD0842EDFu, // next weapon
    0xF78D7337u, // previous weapon
    0x889A626Fu, // vehicle weapon
    0xDE794E3Eu, // cover (R1/RB)
    0xCEE12B50u, // special ability
    0xE30CD707u, // reload (Circle/B)
    0xB2F377E8u, // melee (Circle/B)
    0xCEFD9220u, // enter vehicle (Triangle/Y)
    0x07CE1E61u, // attack
    0xF84FA74Fu, // aim
    0xF8982F00u, // lock-on
    0xD9D0E1C0u, // jump
    0x8FFC75D6u, // sprint
    0x06052D11u, // dive
    0x972F8D1Eu, // character wheel
    0x4CF871D0u, // phone
    0x0F39B3D4u, // radar mode
    0xE8342FF2u, // multiplayer info
    0x580C4473u, // HUD special
    0x7DCA9C75u, // talk
    0xB73BCA77u, // context
    0xF19BE385u, // context secondary
    0xF6BB7378u, // interact
    0x424BD2D2u, // interact alt
    0x22E0F7E7u, // radio
    0x9785CE13u, // radio alt
    0x9959A6F0u, // look behind
};

// Camera axes blocked ONLY while the wheel is actively open (immediately free on release!)
constexpr uint32_t kWheelCamBlock[] = {
    0xA987235Fu, // look LR (camera)
    0xD2047988u, // look UD (camera)
};

// GTA VI 1.0.2.1 PAD:: fallback hashes (only queried if direct HID/SDL3/XInput pad is absent)
constexpr uint32_t kBtnDLeft[] = {0xAD7FCC5Bu, 0x1AF81D9Eu, 0xA65EBAB4u};
constexpr uint32_t kBtnA[]     = {0x43DBF61Fu, 0x37933367u, 0xC7B5340Au};
constexpr uint32_t kBtnB[]     = {0x308588E6u, 0x22A3B800u, 0x156F7119u};
constexpr uint32_t kBtnX[]     = {0xFBD7B3E6u, 0xA4DB0458u, 0x6DB8C62Fu};
constexpr uint32_t kBtnY[]     = {0xD596CFB0u, 0x771D6E13u, 0x7C0162C0u};
constexpr uint32_t kBtnLB[]    = {0xCBD5B26Eu, 0xE624C062u, 0xE885EF16u};
constexpr uint32_t kBtnRB[]    = {0x110AD1D2u, 0x91E9231Cu, 0x17BEC168u};
constexpr uint32_t kBtnLT[]    = {0x26E9DC00u, 0x2B314A1Eu, 0x51104035u};
constexpr uint32_t kBtnRT[]    = {0x8CC9CD42u, 0x26E9CD17u, 0x6FED71BCu};
constexpr uint32_t kTrigLT[]   = {0xF84FA74Fu, 0x26E9DC00u, 0x2B314A1Eu, 0x51104035u};
constexpr uint32_t kTrigRT[]   = {0x07CE1E61u, 0x8CC9CD42u, 0x26E9CD17u, 0x6FED71BCu};
constexpr uint32_t kAxisRX[]   = {0xA6B769E9u, 0x3D23549Au, 0xA987235Fu};
constexpr uint32_t kAxisRY[]   = {0x27A5EBC0u, 0xEB4130DFu, 0xD2047988u};

const KeroseneApiV1* g_api = nullptr;
KeroHud g_hud = 0;

// Static wheel textures
bool g_fn_loaded = false;
KeroTexture g_tex_vignette = 0;
KeroTexture g_tex_base = 0;
KeroTexture g_tex_glow = 0;
KeroTexture g_tex_sel[kSlots]{};
KeroTexture g_tex_arc[kSlots]{};

bool g_cl_loaded = false;
KeroTexture g_tex_cl_bg = 0;
KeroTexture g_tex_cl_sel[kSlots]{};

// Icon texture cache (up to 200 entries — holds all 137 emote icons with zero evictions!)
struct IconEntry {
    std::string path;
    KeroTexture tex = 0;
};
std::list<IconEntry> g_icon_lru;
std::unordered_map<std::string, std::list<IconEntry>::iterator> g_icon_map;

// Background texture pre-warmer (loads 2 PNGs per tick -> init() < 2ms, zero scroll/open stutter!)
std::deque<int> g_prewarm_icons;
int g_prewarm_stage = 0; // 0 = base fn textures, 1 = icons, 2 = done
int g_prewarm_base_idx = 0;

// Wheel state & Fortnite WidgetAnimation timings
bool g_open = false;
bool g_hud_visible = false;
bool g_hotkey_down = false;
int g_wheel_vk = 'B';
bool g_vk_prev[256]{};
bool g_pad_hold_down = false;
bool g_pad_direct_opened = false;
bool g_combo_guard = false;
bool g_cancelled = false;
bool g_release_wait = false;
bool g_mouse_moved = false;
bool g_mouse_anchor_set = false;
float g_mouse_x0 = 0.0f;
float g_mouse_y0 = 0.0f;
double g_pad_hold_t = 0.0;
double g_grace_t = 0.0;
int g_page = 0;
int g_slot = -1; // 0..7 or -1
int g_last_slot = -1;
float g_open_t = 0.0f;
float g_seg_t = 1.0f;
float g_page_t = 1.0f;
int g_page_dir = 1;
float g_slot_a[kSlots]{};

inline bool vk_down(int vk)
{
    if (vk <= 0 || vk >= 256) return false;
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

inline bool vk_pressed(int vk)
{
    if (vk <= 0 || vk >= 256) return false;
    return vk_down(vk) && !g_vk_prev[vk];
}

int detect_held_hotkey_vk(int fallback_vk)
{
    if (vk_down(fallback_vk)) return fallback_vk;
    for (int vk = 'A'; vk <= 'Z'; ++vk) if (vk_down(vk)) return vk;
    for (int vk = '0'; vk <= '9'; ++vk) if (vk_down(vk)) return vk;
    for (int vk = VK_F1; vk <= VK_F12; ++vk) if (vk_down(vk)) return vk;
    static constexpr int kExtra[] = {VK_OEM_3, VK_OEM_MINUS, VK_OEM_PLUS, VK_OEM_4, VK_OEM_6, VK_OEM_1, VK_OEM_7, VK_OEM_2, VK_TAB, VK_CAPITAL};
    for (int vk : kExtra) {
        if (vk_down(vk)) return vk;
    }
    return fallback_vk;
}

struct DirectPadState {
    bool connected = false;
    bool dleft = false;
    bool a = false, b = false, x = false, y = false;
    bool lb = false, rb = false, lt = false, rt = false;
    float lx = 0.0f, ly = 0.0f;
    float rx = 0.0f, ry = 0.0f;
};

struct XInputGamepadLite {
    WORD wButtons;
    BYTE bLeftTrigger;
    BYTE bRightTrigger;
    SHORT sThumbLX;
    SHORT sThumbLY;
    SHORT sThumbRX;
    SHORT sThumbRY;
};
struct XInputStateLite {
    DWORD dwPacketNumber;
    XInputGamepadLite Gamepad;
};

DirectPadState g_last_pad{};

// Fast zero-lag direct controller reader (100% immune to InputGate).
// IMPORTANT: Keep each stick vector (lx,ly) and (rx,ry) intact as a pair from ONE source (preferring
// calibrated SDL3 when connected) — never mix X from one API with Y from another!
DirectPadState read_direct_pad(bool full_read)
{
    DirectPadState out{};
    float best_l2 = 0.0f;
    float best_r2 = 0.0f;
    auto take_l = [&](float x, float y) {
        const float m2 = x * x + y * y;
        if (m2 > best_l2) { best_l2 = m2; out.lx = x; out.ly = y; }
    };
    auto take_r = [&](float x, float y) {
        const float m2 = x * x + y * y;
        if (m2 > best_r2) { best_r2 = m2; out.rx = x; out.ry = y; }
    };

    // 1) SDL3 Gamepad API first (Vodka/LARP's native calibrated DS4/DualSense/Switch/Xbox driver)
    bool sdl_connected = false;
    if (HMODULE sdl = GetModuleHandleW(L"SDL3.dll")) {
        using GetGamepadsFn = uint32_t* (*)(int*);
        using GetGpFromIdFn = void* (*)(uint32_t);
        using GetGpBtnFn = uint8_t (*)(void*, int);
        using GetGpAxisFn = int16_t (*)(void*, int);
        using SdlFreeFn = void (*)(void*);
        static auto p_get_gps = reinterpret_cast<GetGamepadsFn>(GetProcAddress(sdl, "SDL_GetGamepads"));
        static auto p_from_id = reinterpret_cast<GetGpFromIdFn>(GetProcAddress(sdl, "SDL_GetGamepadFromID"));
        static auto p_btn = reinterpret_cast<GetGpBtnFn>(GetProcAddress(sdl, "SDL_GetGamepadButton"));
        static auto p_axis = reinterpret_cast<GetGpAxisFn>(GetProcAddress(sdl, "SDL_GetGamepadAxis"));
        static auto p_free = reinterpret_cast<SdlFreeFn>(GetProcAddress(sdl, "SDL_free"));
        if (p_get_gps && p_from_id && p_btn && p_axis && p_free) {
            int cnt = 0;
            if (uint32_t* ids = p_get_gps(&cnt)) {
                for (int i = 0; i < cnt; ++i) {
                    void* gp = p_from_id(ids[i]);
                    if (!gp) continue;
                    sdl_connected = true;
                    out.connected = true;
                    out.dleft = out.dleft || (p_btn(gp, 13) != 0);
                    out.lb    = out.lb    || (p_btn(gp, 9) != 0);
                    out.rb    = out.rb    || (p_btn(gp, 10) != 0);
                    take_l(static_cast<float>(p_axis(gp, 0)) / 32767.0f,
                           -static_cast<float>(p_axis(gp, 1)) / 32767.0f);
                    if (full_read) {
                        out.a = out.a || (p_btn(gp, 0) != 0);
                        out.b = out.b || (p_btn(gp, 1) != 0);
                        out.x = out.x || (p_btn(gp, 2) != 0);
                        out.y = out.y || (p_btn(gp, 3) != 0);
                        take_r(static_cast<float>(p_axis(gp, 2)) / 32767.0f,
                               -static_cast<float>(p_axis(gp, 3)) / 32767.0f);
                        const float lt = static_cast<float>(p_axis(gp, 4)) / 32767.0f;
                        const float rt = static_cast<float>(p_axis(gp, 5)) / 32767.0f;
                        if (lt > 0.45f) out.lt = true;
                        if (rt > 0.45f) out.rt = true;
                    }
                }
                p_free(ids);
            }
        }
    }

    // 2) Live per-handle Sony/Nintendo HID sniffer (used when SDL3 didn't expose the pad, e.g. standalone layers)
    if (!sdl_connected) {
        vi_pose::SniffedPad sp{};
        if (vi_pose::get_sniffed_pad(sp) && sp.active) {
            out.connected = true;
            out.dleft = out.dleft || sp.dleft;
            out.lb = out.lb || sp.lb;
            out.rb = out.rb || sp.rb;
            take_l(sp.lx, sp.ly);
            if (full_read) {
                out.a = out.a || sp.a; out.b = out.b || sp.b;
                out.x = out.x || sp.x; out.y = out.y || sp.y;
                out.lt = out.lt || sp.lt; out.rt = out.rt || sp.rt;
                take_r(sp.rx, sp.ry);
            }
        }
    }

    // 3) XInput fallback (Xbox / DS4Windows / Steam Input / VIctory — only if neither SDL3 nor HID connected)
    if (!out.connected) {
        using XInputGetStateFn = DWORD(WINAPI*)(DWORD, XInputStateLite*);
        static XInputGetStateFn p_xi = nullptr;
        static bool xi_tried = false;
        if (!xi_tried) {
            xi_tried = true;
            HMODULE xm = GetModuleHandleW(L"xinput1_4.dll");
            if (!xm) xm = GetModuleHandleW(L"xinput9_1_0.dll");
            if (!xm) xm = LoadLibraryW(L"xinput1_4.dll");
            if (xm) p_xi = reinterpret_cast<XInputGetStateFn>(GetProcAddress(xm, "XInputGetState"));
        }
        if (p_xi) {
            for (DWORD u = 0; u < 4; ++u) {
                XInputStateLite st{};
                if (p_xi(u, &st) != ERROR_SUCCESS) continue;
                out.connected = true;
                const WORD w = st.Gamepad.wButtons;
                out.dleft = out.dleft || ((w & 0x0004u) != 0);
                out.lb    = out.lb    || ((w & 0x0100u) != 0);
                out.rb    = out.rb    || ((w & 0x0200u) != 0);
                take_l(static_cast<float>(st.Gamepad.sThumbLX) / 32767.0f,
                       static_cast<float>(st.Gamepad.sThumbLY) / 32767.0f);
                if (full_read) {
                    out.a = out.a || ((w & 0x1000u) != 0);
                    out.b = out.b || ((w & 0x2000u) != 0);
                    out.x = out.x || ((w & 0x4000u) != 0);
                    out.y = out.y || ((w & 0x8000u) != 0);
                    if (st.Gamepad.bLeftTrigger > 115) out.lt = true;
                    if (st.Gamepad.bRightTrigger > 115) out.rt = true;
                    take_r(static_cast<float>(st.Gamepad.sThumbRX) / 32767.0f,
                           static_cast<float>(st.Gamepad.sThumbRY) / 32767.0f);
                }
            }
        }
    }
    g_last_pad = out;
    return out;
}

struct PadEdgeState {
    bool a = false, b = false, x = false, y = false;
    bool lb = false, rb = false, lt = false, rt = false;
};
PadEdgeState g_pad_prev{};

template <size_t N>
bool any_ctrl_pressed(const uint32_t (&hashes)[N])
{
    for (uint32_t h : hashes) {
        if (vi_nat::is_control_pressed(h)) return true;
    }
    return false;
}

template <size_t N>
bool any_trig_down(const uint32_t (&hashes)[N])
{
    for (uint32_t h : hashes) {
        const float v = vi_nat::get_control_unbound_normal(h);
        if (v == v && v > 0.45f) return true;
    }
    return false;
}

template <size_t N>
float read_game_axis(const uint32_t (&hashes)[N], bool invert)
{
    float best = 0.0f;
    for (uint32_t h : hashes) {
        float v = vi_nat::get_control_normal(h);
        if (v != v || std::fabs(v) < 0.01f)
            v = vi_nat::get_control_unbound_normal(h);
        if (v == v && std::fabs(v) > std::fabs(best))
            best = v;
    }
    return (std::fabs(best) > 0.01f) ? (invert ? -best : best) : 0.0f;
}

std::string wide_to_utf8(const std::wstring& w)
{
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

uint32_t rgba(float r, float g, float b, float a)
{
    const auto c = [](float v) -> uint32_t {
        return static_cast<uint32_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
    };
    return (c(r) << 24) | (c(g) << 16) | (c(b) << 8) | c(a);
}

float ease_out(float t)
{
    const float u = 1.0f - std::clamp(t, 0.0f, 1.0f);
    return 1.0f - u * u * u;
}

float ease_out_back(float t)
{
    const float x = std::clamp(t, 0.0f, 1.0f);
    constexpr float c1 = 1.45f;
    constexpr float c3 = c1 + 1.0f;
    const float u = x - 1.0f;
    return 1.0f + c3 * u * u * u + c1 * u * u;
}

void ensure_fn_textures()
{
    if (g_fn_loaded || !g_api || !KEROSENE_API_HAS(g_api, texture_load)) return;
    g_fn_loaded = true;
    const std::string dir = wide_to_utf8(vi_rt::paths().ui_dir) + "fn\\";
    if (!g_tex_vignette) g_tex_vignette = g_api->texture_load(g_api->context, (dir + "fn_vignette.png").c_str());
    if (!g_tex_base) g_tex_base = g_api->texture_load(g_api->context, (dir + "fn_wheel_base.png").c_str());
    if (!g_tex_glow) g_tex_glow = g_api->texture_load(g_api->context, (dir + "fn_glow.png").c_str());
    for (int i = 0; i < kSlots; ++i) {
        if (!g_tex_sel[i]) g_tex_sel[i] = g_api->texture_load(g_api->context, (dir + "fn_sel_" + std::to_string(i) + ".png").c_str());
        if (!g_tex_arc[i]) g_tex_arc[i] = g_api->texture_load(g_api->context, (dir + "fn_arc_" + std::to_string(i) + ".png").c_str());
    }
    g_prewarm_base_idx = 19;
    if (g_prewarm_stage == 0) g_prewarm_stage = 1;
}

void ensure_classic_textures()
{
    if (g_cl_loaded || !g_api || !KEROSENE_API_HAS(g_api, texture_load)) return;
    g_cl_loaded = true;
    const std::string dir = wide_to_utf8(vi_rt::paths().rdr_dir);
    g_tex_cl_bg = g_api->texture_load(g_api->context, (dir + "wheel_bg.png").c_str());
    for (int i = 0; i < kSlots; ++i) {
        g_tex_cl_sel[i] = g_api->texture_load(g_api->context, (dir + "wheel_sel" + std::to_string(i) + ".png").c_str());
    }
}

KeroTexture get_icon_texture(int emote_idx)
{
    if (!g_api || !KEROSENE_API_HAS(g_api, texture_load)) return 0;
    const std::string path = vi_rt::emote_icon_path_utf8(emote_idx);
    if (path.empty()) return 0;
    auto it = g_icon_map.find(path);
    if (it != g_icon_map.end()) {
        g_icon_lru.splice(g_icon_lru.begin(), g_icon_lru, it->second);
        return it->second->tex;
    }
    if (g_icon_lru.size() >= kMaxIconTextures) {
        const auto& old = g_icon_lru.back();
        if (old.tex) g_api->texture_release(g_api->context, old.tex);
        g_icon_map.erase(old.path);
        g_icon_lru.pop_back();
    }
    const KeroTexture t = g_api->texture_load(g_api->context, path.c_str());
    g_icon_lru.push_front({path, t});
    g_icon_map[path] = g_icon_lru.begin();
    return t;
}

// Gradually pre-warm wheel & emote PNG textures (1 PNG every 3 ticks, only when idle -> zero stutters!)
void prewarm_step()
{
    if (g_prewarm_stage >= 2 || !g_api || !KEROSENE_API_HAS(g_api, texture_load)) return;
    static int skip_ctr = 0;
    if ((++skip_ctr % 3) != 0) return;
    if (g_prewarm_stage == 0) {
        const std::string dir = wide_to_utf8(vi_rt::paths().ui_dir) + "fn\\";
        if (g_prewarm_base_idx < 19) {
            if (g_prewarm_base_idx == 0 && !g_tex_vignette) g_tex_vignette = g_api->texture_load(g_api->context, (dir + "fn_vignette.png").c_str());
            else if (g_prewarm_base_idx == 1 && !g_tex_base) g_tex_base = g_api->texture_load(g_api->context, (dir + "fn_wheel_base.png").c_str());
            else if (g_prewarm_base_idx == 2 && !g_tex_glow) g_tex_glow = g_api->texture_load(g_api->context, (dir + "fn_glow.png").c_str());
            else if (g_prewarm_base_idx < 11) {
                const int s = g_prewarm_base_idx - 3;
                if (!g_tex_sel[s]) g_tex_sel[s] = g_api->texture_load(g_api->context, (dir + "fn_sel_" + std::to_string(s) + ".png").c_str());
            } else {
                const int s = g_prewarm_base_idx - 11;
                if (!g_tex_arc[s]) g_tex_arc[s] = g_api->texture_load(g_api->context, (dir + "fn_arc_" + std::to_string(s) + ".png").c_str());
            }
            ++g_prewarm_base_idx;
        }
        if (g_prewarm_base_idx >= 19) {
            g_fn_loaded = true;
            g_prewarm_stage = 1;
        }
        return;
    }
    if (!g_prewarm_icons.empty()) {
        const int idx = g_prewarm_icons.front();
        g_prewarm_icons.pop_front();
        get_icon_texture(idx);
    }
    if (g_prewarm_icons.empty()) g_prewarm_stage = 2;
}

void release_all_textures()
{
    if (!g_api || !KEROSENE_API_HAS(g_api, texture_release)) return;
    auto rel = [](KeroTexture& t) {
        if (t) { g_api->texture_release(g_api->context, t); t = 0; }
    };
    rel(g_tex_vignette); rel(g_tex_base); rel(g_tex_glow);
    for (int i = 0; i < kSlots; ++i) { rel(g_tex_sel[i]); rel(g_tex_arc[i]); rel(g_tex_cl_sel[i]); }
    rel(g_tex_cl_bg);
    for (auto& e : g_icon_lru) {
        if (e.tex) g_api->texture_release(g_api->context, e.tex);
    }
    g_icon_lru.clear();
    g_icon_map.clear();
    g_prewarm_icons.clear();
    g_fn_loaded = false;
    g_cl_loaded = false;
}

void draw_pill(float cx, float cy, const char* text, float font_sz, uint32_t bg, uint32_t fg,
               float pad_x, float pad_y, float radius, uint32_t border = 0)
{
    void* c = g_api->context;
    KeroTextStyleV1 ts = KEROSENE_TEXT_STYLE(font_sz, fg);
    ts.font = KEROSENE_FONT_CONDENSED;
    ts.flags = KEROSENE_TEXT_CENTER | KEROSENE_TEXT_MIDDLE;
    float th = font_sz;
    const float tw = g_api->measure_text(c, text, &ts, &th);
    const float pw = tw + pad_x * 2.0f;
    const float ph = th + pad_y * 2.0f;
    KeroBoxStyleV1 bs = {sizeof(bs)};
    bs.fill = bg;
    bs.radius = radius;
    bs.border = border;
    bs.border_width = border ? 1.2f : 0.0f;
    g_api->draw_box(c, cx - pw * 0.5f, cy - ph * 0.5f, pw, ph, &bs);
    g_api->draw_text_ex(c, cx, cy, text, &ts);
}

std::string to_upper_ascii(const std::string& s)
{
    std::string out = s;
    for (char& ch : out)
        if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 32);
    return out;
}

void open_wheel(bool direct_pad_src)
{
    if (g_open) return;
    if (vi_rt::is_wheel_blocked()) return;
    g_open = true;
    g_cancelled = false;
    g_release_wait = false;
    g_pad_direct_opened = direct_pad_src;
    g_mouse_moved = false;
    g_mouse_anchor_set = false;
    g_slot = -1;
    g_last_slot = -1;
    g_seg_t = 0.0f;
    g_page_t = 1.0f;
    for (int i = 0; i < kSlots; ++i) g_slot_a[i] = 0.0f;

    // Settle pad edges on open so any button already held does not trigger immediately
    const DirectPadState dp = read_direct_pad(true);
    g_pad_prev.a  = dp.a;  g_pad_prev.b  = dp.b;  g_pad_prev.x  = dp.x;  g_pad_prev.y  = dp.y;
    g_pad_prev.lb = dp.lb; g_pad_prev.rb = dp.rb; g_pad_prev.lt = dp.lt; g_pad_prev.rt = dp.rt;

    vi_pose::set_wheel_gate(true, true);
    if (vi_rt::settings().slow_wheel)
        vi_nat::set_time_scale(0.25f);
    vi_rt::play_ui_sfx("open");
}

void close_wheel(bool commit_selection)
{
    if (!g_open) return;
    g_open = false;
    g_grace_t = 0.25;
    g_release_wait = true;
    vi_pose::set_wheel_gate(false, true);
    if (vi_rt::settings().slow_wheel)
        vi_nat::set_time_scale(1.0f);
    const auto& pages = vi_rt::wheel_pages();
    if (commit_selection && !g_cancelled && g_slot >= 0 && g_page >= 0 && g_page < static_cast<int>(pages.size())) {
        const auto& pg = pages[static_cast<size_t>(g_page)];
        if (g_slot < static_cast<int>(pg.emote_indices.size())) {
            vi_rt::play_ui_sfx("select");
            vi_rt::play_emote(pg.emote_indices[static_cast<size_t>(g_slot)]);
            return;
        }
    }
    vi_rt::play_ui_sfx("close");
}

void step_page(int delta)
{
    const auto& pages = vi_rt::wheel_pages();
    if (pages.size() <= 1) return;
    const int n = static_cast<int>(pages.size());
    g_page = (g_page + delta % n + n) % n;
    g_page_t = 0.0f;
    g_page_dir = delta >= 0 ? 1 : -1;
    g_seg_t = 0.0f;
    if (g_slot >= static_cast<int>(pages[static_cast<size_t>(g_page)].emote_indices.size()))
        g_slot = -1;
    vi_rt::play_ui_sfx("tick");
}

// ---- HUD Draw Callback (1080-unit coordinate space, auto-scaled to any resolution) --------------

void draw_classic(const KeroHudFrameV1* f)
{
    ensure_classic_textures();
    void* c = g_api->context;
    const auto& pages = vi_rt::wheel_pages();
    const auto& cat = vi_rt::catalog();
    const float sc_user = std::clamp(vi_rt::settings().wheel_scale, 0.7f, 1.4f);
    const float size = std::min(f->width, f->height) * 0.62f * sc_user;
    const float sc = size / 512.0f;
    const float cx = f->width * 0.5f;
    const float cy = f->height * 0.5f;
    const float x0 = cx - size * 0.5f;
    const float y0 = cy - size * 0.5f;

    g_api->draw_rect(c, 0, 0, f->width, f->height, rgba(0, 0, 0, 0.25f));
    if (g_tex_cl_bg) {
        g_api->draw_image(c, g_tex_cl_bg, x0, y0, size, size, 0.96f);
    } else {
        g_api->draw_circle(c, cx, cy, size * 0.5f, 0.0f, rgba(0.15f, 0.16f, 0.24f, 0.92f));
    }
    if (g_slot >= 0 && g_slot < kSlots && g_tex_cl_sel[g_slot])
        g_api->draw_image(c, g_tex_cl_sel[g_slot], x0, y0, size, size, 1.0f);

    const float icon = 104.0f * sc;
    const float ring_r = 178.0f * sc;
    if (g_page >= 0 && g_page < static_cast<int>(pages.size())) {
        const auto& pg = pages[static_cast<size_t>(g_page)];
        for (int i = 0; i < kSlots; ++i) {
            if (i >= static_cast<int>(pg.emote_indices.size())) continue;
            const int eidx = pg.emote_indices[static_cast<size_t>(i)];
            const auto& e = cat[static_cast<size_t>(eidx)];
            const float a = static_cast<float>(i) * (2.0f * kPi / static_cast<float>(kSlots));
            const float ix = cx + std::sin(a) * ring_r;
            const float iy = cy - std::cos(a) * ring_r;
            const bool sel = (g_slot == i);
            const float s = sel ? (icon * 1.12f) : icon;
            const float alpha = sel ? 1.0f : 0.72f;
            const KeroTexture tex = get_icon_texture(eidx);
            if (tex) {
                g_api->draw_image(c, tex, ix - s * 0.5f, iy - s * 0.5f, s, s, alpha);
            } else {
                KeroTextStyleV1 ts = KEROSENE_TEXT_STYLE(16.0f * sc, rgba(1, 1, 1, alpha));
                ts.flags = KEROSENE_TEXT_CENTER | KEROSENE_TEXT_MIDDLE | KEROSENE_TEXT_WRAP;
                ts.max_width = 120.0f * sc;
                ts.max_lines = 2;
                g_api->draw_text_ex(c, ix, iy, to_upper_ascii(e.label).c_str(), &ts);
            }
            if (e.is_experimental) {
                draw_pill(ix, iy - s * 0.46f, "EXP", 12.0f * sc, rgba(1.0f, 0.45f, 0.14f, alpha * 0.96f),
                          rgba(0.06f, 0.07f, 0.12f, alpha), 5.0f * sc, 2.0f * sc, 4.0f * sc);
            } else if (e.is_new) {
                draw_pill(ix, iy - s * 0.46f, "NEW", 12.0f * sc, rgba(1.0f, 0.84f, 0.12f, alpha * 0.96f),
                          rgba(0.06f, 0.07f, 0.12f, alpha), 5.0f * sc, 2.0f * sc, 4.0f * sc);
            }
        }
    }

    const vi_cat::EmoteDef* sel_e = nullptr;
    if (g_page >= 0 && g_page < static_cast<int>(pages.size()) && g_slot >= 0) {
        const auto& pg = pages[static_cast<size_t>(g_page)];
        if (g_slot < static_cast<int>(pg.emote_indices.size()))
            sel_e = &cat[static_cast<size_t>(pg.emote_indices[static_cast<size_t>(g_slot)])];
    }
    if (sel_e) {
        KeroTextStyleV1 ts = KEROSENE_TEXT_STYLE(24.0f * sc, rgba(1, 1, 1, 1));
        ts.font = KEROSENE_FONT_IMPACT;
        ts.flags = KEROSENE_TEXT_CENTER | KEROSENE_TEXT_MIDDLE | KEROSENE_TEXT_WRAP;
        ts.max_width = 175.0f * sc;
        ts.max_lines = 2;
        g_api->draw_text_ex(c, cx, cy - 14.0f * sc, to_upper_ascii(sel_e->label).c_str(), &ts);
    }
    char sub[64];
    std::snprintf(sub, sizeof(sub), "EMOTES  %d/%zu", g_page + 1, pages.size());
    KeroTextStyleV1 ss = KEROSENE_TEXT_STYLE(16.0f * sc, rgba(0.75f, 0.78f, 0.90f, 0.95f));
    ss.font = KEROSENE_FONT_CONDENSED;
    ss.flags = KEROSENE_TEXT_CENTER | KEROSENE_TEXT_MIDDLE;
    g_api->draw_text_ex(c, cx, cy + 28.0f * sc, sub, &ss);
}

void draw_fortnite(const KeroHudFrameV1* f)
{
    ensure_fn_textures();
    if (g_open_t <= 0.005f) return;
    void* c = g_api->context;
    const auto& pages = vi_rt::wheel_pages();
    const auto& cat = vi_rt::catalog();
    const auto& cfg = vi_rt::settings();

    const float ease_open = g_open ? ease_out_back(g_open_t) : (0.94f + 0.06f * g_open_t);
    const float alpha_all = std::clamp(g_open ? ease_out(g_open_t) : g_open_t, 0.0f, 1.0f);
    const float seg_e = ease_out(g_seg_t);
    const float sub_op = 0.20f + 0.80f * seg_e;
    const float page_e = ease_out(g_page_t);
    const float slide_x = (1.0f - page_e) * 30.0f * static_cast<float>(g_page_dir);
    const float page_a = alpha_all * (0.15f + 0.85f * page_e);

    const float sc_user = std::clamp(cfg.wheel_scale, 0.7f, 1.4f);
    const float base_size = std::min(f->width, f->height) * 0.68f * sc_user;
    const float size = base_size * (0.86f + 0.14f * ease_open);
    const float sc = size / 1024.0f;
    const float cx = f->width * 0.5f;
    const float cy = f->height * 0.5f;
    const float x0 = cx - size * 0.5f;
    const float y0 = cy - size * 0.5f;

    g_api->draw_rect(c, 0, 0, f->width, f->height, rgba(0.02f, 0.03f, 0.06f, 0.34f * alpha_all));
    if (g_tex_vignette)
        g_api->draw_image(c, g_tex_vignette, cx - size * 0.72f, cy - size * 0.72f, size * 1.44f, size * 1.44f, 0.88f * alpha_all);

    if (g_tex_base) {
        g_api->draw_image(c, g_tex_base, x0, y0, size, size, alpha_all);
    } else {
        g_api->draw_circle(c, cx, cy, size * 0.45f, 0.0f, rgba(0.05f, 0.06f, 0.09f, 0.82f * alpha_all));
    }

    if (g_slot >= 0 && g_slot < kSlots) {
        if (g_tex_sel[g_slot])
            g_api->draw_image(c, g_tex_sel[g_slot], x0, y0, size, size, alpha_all * (0.45f + 0.55f * sub_op));
        if (g_tex_arc[g_slot])
            g_api->draw_image(c, g_tex_arc[g_slot], x0, y0, size, size, alpha_all * sub_op);
    }

    const float ring_r = 0.708f * (size * 0.5f);
    const float key_r = 0.825f * (size * 0.5f);
    constexpr float key_ang_off = 0.24f;
    const float icon_base = 156.0f * sc;

    const vi_rt::WheelPage* pg = (g_page >= 0 && g_page < static_cast<int>(pages.size()))
                                     ? &pages[static_cast<size_t>(g_page)]
                                     : nullptr;
    if (pg) {
        for (int i = 0; i < kSlots; ++i) {
            if (i >= static_cast<int>(pg->emote_indices.size())) continue;
            const int eidx = pg->emote_indices[static_cast<size_t>(i)];
            const auto& e = cat[static_cast<size_t>(eidx)];
            const float a = static_cast<float>(i) * (2.0f * kPi / static_cast<float>(kSlots));
            const float ix = cx + std::sin(a) * ring_r + slide_x;
            const float iy = cy - std::cos(a) * ring_r;
            const float ea = g_slot_a[i];
            const float icon_s = icon_base * (0.94f + 0.15f * ea);
            const float ia = page_a * (0.68f + 0.32f * ea);

            if (ea > 0.02f && g_tex_glow) {
                float gr = 1.0f, gg = 1.0f, gb = 1.0f;
                if (!e.group.empty()) { gr = 0.25f; gg = 0.78f; gb = 1.0f; }
                else if (e.is_experimental) { gr = 1.0f; gg = 0.52f; gb = 0.15f; }
                else if (e.walk) { gr = 0.28f; gg = 0.95f; gb = 0.62f; }
                else if (e.is_new) { gr = 1.0f; gg = 0.86f; gb = 0.20f; }
                const float gs = icon_s * 1.42f;
                g_api->draw_image_glow(c, g_tex_glow, ix - gs * 0.5f, iy - gs * 0.5f, gs, gs, rgba(gr, gg, gb, 0.45f * ea * page_a));
            }

            const KeroTexture tex = get_icon_texture(eidx);
            if (tex) {
                g_api->draw_image(c, tex, ix - icon_s * 0.5f, iy - icon_s * 0.5f, icon_s, icon_s, ia);
            } else {
                KeroTextStyleV1 ts = KEROSENE_TEXT_STYLE(18.0f * sc, rgba(1, 1, 1, ia));
                ts.font = KEROSENE_FONT_CONDENSED;
                ts.flags = KEROSENE_TEXT_CENTER | KEROSENE_TEXT_MIDDLE | KEROSENE_TEXT_WRAP | KEROSENE_TEXT_SHADOW;
                ts.max_width = 148.0f * sc;
                ts.max_lines = 2;
                g_api->draw_text_ex(c, ix, iy, to_upper_ascii(e.label).c_str(), &ts);
            }

            if (e.is_experimental) {
                draw_pill(ix, iy - icon_s * 0.50f, "EXP", 14.0f * sc,
                          rgba(1.0f, 0.46f, 0.12f, page_a * 0.96f), rgba(0.05f, 0.06f, 0.10f, page_a),
                          7.0f * sc, 2.5f * sc, 5.0f * sc);
            } else if (e.is_new) {
                draw_pill(ix, iy - icon_s * 0.50f, "NEW", 14.0f * sc,
                          rgba(1.0f, 0.84f, 0.12f, page_a * 0.96f), rgba(0.05f, 0.06f, 0.10f, page_a),
                          7.0f * sc, 2.5f * sc, 5.0f * sc);
            }

            if (!e.group.empty()) {
                char tag[16];
                std::snprintf(tag, sizeof(tag), "%zuP", e.group.size() + 1);
                draw_pill(ix, iy + icon_s * 0.50f, tag, 14.0f * sc,
                          rgba(0.10f, 0.62f, 1.0f, page_a * 0.94f), rgba(1, 1, 1, page_a),
                          7.0f * sc, 2.0f * sc, 5.0f * sc);
            } else if (e.walk) {
                draw_pill(ix, iy + icon_s * 0.50f, "WALK", 14.0f * sc,
                          rgba(0.12f, 0.82f, 0.48f, page_a * 0.92f), rgba(0.04f, 0.08f, 0.06f, page_a),
                          7.0f * sc, 2.0f * sc, 5.0f * sc);
            }

            const float ka = a + key_ang_off;
            const float kx = cx + std::sin(ka) * key_r + slide_x * 0.35f;
            const float ky = cy - std::cos(ka) * key_r;
            const bool sel = (g_slot == i);
            char num[4];
            std::snprintf(num, sizeof(num), "%d", i + 1);
            draw_pill(kx, ky, num, 14.0f * sc,
                      sel ? rgba(1, 1, 1, alpha_all * 0.96f) : rgba(0.05f, 0.06f, 0.10f, alpha_all * 0.62f),
                      sel ? rgba(0.05f, 0.06f, 0.10f, alpha_all) : rgba(0.88f, 0.90f, 0.96f, alpha_all),
                      6.0f * sc, 2.0f * sc, 5.0f * sc, sel ? 0u : rgba(1, 1, 1, 0.16f * alpha_all));
        }
    }

    const float top_y = cy - base_size * 0.535f;
    const char* tab_title = pg ? pg->title.c_str() : "EMOTES";
    KeroTextStyleV1 tab_s = KEROSENE_TEXT_STYLE(22.0f * sc, rgba(1, 1, 1, page_a));
    tab_s.font = KEROSENE_FONT_CONDENSED;
    tab_s.flags = KEROSENE_TEXT_CENTER | KEROSENE_TEXT_MIDDLE;
    float tab_h = 22.0f * sc;
    const float tab_w = g_api->measure_text(c, tab_title, &tab_s, &tab_h);
    const float bw = std::max(210.0f * sc, tab_w + 74.0f * sc);
    const float bh = tab_h + 18.0f * sc;
    KeroBoxStyleV1 tab_box = {sizeof(tab_box)};
    tab_box.fill = rgba(0.05f, 0.07f, 0.12f, 0.80f * alpha_all);
    tab_box.radius = bh * 0.5f;
    tab_box.border = rgba(1, 1, 1, 0.22f * alpha_all);
    tab_box.border_width = 1.2f;
    g_api->draw_box(c, cx - bw * 0.5f, top_y - bh * 0.5f, bw, bh, &tab_box);
    g_api->draw_text_ex(c, cx + slide_x * 0.5f, top_y, tab_title, &tab_s);

    const char* lbtn = cfg.bumpers_page ? "L1" : "L2";
    const char* rbtn = cfg.bumpers_page ? "R1" : "R2";
    draw_pill(cx - bw * 0.5f - 28.0f * sc, top_y, lbtn, 14.0f * sc,
              rgba(0.06f, 0.08f, 0.14f, 0.80f * alpha_all), rgba(0.90f, 0.93f, 1.0f, alpha_all),
              8.0f * sc, 4.0f * sc, 6.0f * sc, rgba(1, 1, 1, 0.20f * alpha_all));
    draw_pill(cx + bw * 0.5f + 28.0f * sc, top_y, rbtn, 14.0f * sc,
              rgba(0.06f, 0.08f, 0.14f, 0.80f * alpha_all), rgba(0.90f, 0.93f, 1.0f, alpha_all),
              8.0f * sc, 4.0f * sc, 6.0f * sc, rgba(1, 1, 1, 0.20f * alpha_all));

    if (pages.size() > 1) {
        const float dot_y = top_y + 30.0f * sc;
        const int max_dots = std::min<int>(static_cast<int>(pages.size()), 20);
        const float active_w = 20.0f * sc;
        const float idle_w = 6.0f * sc;
        const float dh = 5.5f * sc;
        const float gap = 7.0f * sc;
        const float total_w = static_cast<float>(max_dots - 1) * (idle_w + gap) + (g_page < max_dots ? active_w : idle_w);
        float cur_x = cx - total_w * 0.5f;
        for (int d = 0; d < max_dots; ++d) {
            const bool act = (d == g_page);
            const float dw = act ? active_w : idle_w;
            KeroBoxStyleV1 db = {sizeof(db)};
            db.fill = act ? rgba(1, 1, 1, alpha_all * 0.96f) : rgba(0.72f, 0.78f, 0.90f, alpha_all * 0.36f);
            db.radius = dh * 0.5f;
            g_api->draw_box(c, cur_x, dot_y - dh * 0.5f, dw, dh, &db);
            cur_x += dw + gap;
        }
    }

    const vi_cat::EmoteDef* sel_e = nullptr;
    if (pg && g_slot >= 0 && g_slot < static_cast<int>(pg->emote_indices.size()))
        sel_e = &cat[static_cast<size_t>(pg->emote_indices[static_cast<size_t>(g_slot)])];
    const std::string title_txt = sel_e ? to_upper_ascii(sel_e->label) : "SELECT EMOTE";
    KeroTextStyleV1 title_s = KEROSENE_TEXT_STYLE((title_txt.size() > 16 ? 26.0f : 34.0f) * sc,
                                                  rgba(1, 1, 1, alpha_all * (sel_e ? 1.0f : 0.55f)));
    title_s.font = KEROSENE_FONT_IMPACT;
    title_s.flags = KEROSENE_TEXT_CENTER | KEROSENE_TEXT_MIDDLE | KEROSENE_TEXT_WRAP | KEROSENE_TEXT_SHADOW;
    title_s.max_width = 330.0f * sc;
    title_s.max_lines = 2;
    g_api->draw_text_ex(c, cx, cy - 16.0f * sc, title_txt.c_str(), &title_s);

    const float tag_y = cy + 36.0f * sc;
    if (sel_e) {
        if (!sel_e->group.empty()) {
            char buf[48];
            std::snprintf(buf, sizeof(buf), "GROUP EMOTE  -  %zu PLAYERS", sel_e->group.size() + 1);
            draw_pill(cx, tag_y, buf, 14.5f * sc, rgba(0.08f, 0.56f, 0.96f, 0.92f * alpha_all),
                      rgba(1, 1, 1, alpha_all), 12.0f * sc, 4.0f * sc, 8.0f * sc);
        } else if (sel_e->is_experimental) {
            draw_pill(cx, tag_y, "EXPERIMENTAL PROP", 14.5f * sc, rgba(0.98f, 0.44f, 0.12f, 0.92f * alpha_all),
                      rgba(0.05f, 0.05f, 0.08f, alpha_all), 12.0f * sc, 4.0f * sc, 8.0f * sc);
        } else if (sel_e->walk) {
            draw_pill(cx, tag_y, "TRAVERSAL EMOTE", 14.5f * sc, rgba(0.12f, 0.80f, 0.48f, 0.92f * alpha_all),
                      rgba(0.04f, 0.08f, 0.06f, alpha_all), 12.0f * sc, 4.0f * sc, 8.0f * sc);
        } else if (sel_e->is_new) {
            draw_pill(cx, tag_y, "NEW EMOTE", 14.5f * sc, rgba(1.0f, 0.84f, 0.12f, 0.94f * alpha_all),
                      rgba(0.05f, 0.06f, 0.10f, alpha_all), 12.0f * sc, 4.0f * sc, 8.0f * sc);
        } else if (sel_e->loops) {
            draw_pill(cx, tag_y, "LOOPING", 14.5f * sc, rgba(1, 1, 1, 0.16f * alpha_all),
                      rgba(0.92f, 0.95f, 1.0f, 0.92f * alpha_all), 11.0f * sc, 3.5f * sc, 8.0f * sc,
                      rgba(1, 1, 1, 0.18f * alpha_all));
        }
    }

    char pg_buf[32];
    std::snprintf(pg_buf, sizeof(pg_buf), "%d / %zu", g_page + 1, pages.size());
    KeroTextStyleV1 ps = KEROSENE_TEXT_STYLE(17.0f * sc, rgba(0.78f, 0.84f, 0.96f, 0.90f * alpha_all));
    ps.font = KEROSENE_FONT_CONDENSED;
    ps.flags = KEROSENE_TEXT_CENTER | KEROSENE_TEXT_MIDDLE;
    g_api->draw_text_ex(c, cx, cy + 72.0f * sc, pg_buf, &ps);

    const float bar_y = cy + base_size * 0.545f;
    char l1[128];
    std::snprintf(l1, sizeof(l1), "1-8 / R-STICK  SELECT   -   SCROLL / %s / , .  PAGE   -   0 / CIRCLE  CANCEL",
                  cfg.bumpers_page ? "L1/R1" : "L2/R2");
    draw_pill(cx, bar_y, l1, 15.0f * sc, rgba(0.04f, 0.06f, 0.11f, 0.76f * alpha_all),
              rgba(0.90f, 0.93f, 0.99f, alpha_all), 16.0f * sc, 6.0f * sc, 10.0f * sc,
              rgba(1, 1, 1, 0.15f * alpha_all));

    const bool sync_on = vi_rt::is_party_on();
    char l2[128];
    std::snprintf(l2, sizeof(l2), "%s (Y / TRIANGLE)   -   RESET (R / SQUARE)", sync_on ? "NPC SYNC: ON" : "NPC SYNC");
    draw_pill(cx, bar_y + 36.0f * sc, l2, 15.0f * sc,
              sync_on ? rgba(0.08f, 0.36f, 0.58f, 0.82f * alpha_all) : rgba(0.04f, 0.06f, 0.11f, 0.78f * alpha_all),
              sync_on ? rgba(0.70f, 0.94f, 1.0f, alpha_all) : rgba(0.98f, 0.88f, 0.54f, alpha_all),
              16.0f * sc, 6.0f * sc, 10.0f * sc, rgba(1, 1, 1, 0.14f * alpha_all));
}

void KEROSENE_CALL on_hud_draw(void*, const KeroHudFrameV1* f)
{
    if (!g_api || !f) return;

    // Top-center toast pill
    const auto& tst = vi_rt::toast();
    if (!tst.text.empty() && vi_rt::clock_now() < tst.until_t) {
        const float rem = static_cast<float>(tst.until_t - vi_rt::clock_now());
        const float a = std::clamp(rem / 0.35f, 0.0f, 1.0f);
        draw_pill(f->width * 0.5f, 62.0f, tst.text.c_str(), 20.0f,
                  rgba(0.04f, 0.07f, 0.13f, 0.88f * a), rgba(0.95f, 0.97f, 1.0f, a),
                  20.0f, 9.0f, 12.0f, rgba(0.30f, 0.78f, 1.0f, 0.45f * a));
    }

    // Optional bottom active-emote / NPC-sync status banner (off by default, exact VISE show_hud parity)
    if (vi_rt::settings().show_hud && !g_open) {
        const int idx = vi_rt::current_emote_idx();
        const int guests = vi_rt::party_guest_count();
        if (idx >= 0 || guests > 0) {
            const auto& cat = vi_rt::catalog();
            char sb[160];
            if (idx >= 0 && idx < static_cast<int>(cat.size())) {
                if (guests > 0)
                    std::snprintf(sb, sizeof(sb), "%s%s  -  %d NPCs", cat[static_cast<size_t>(idx)].label.c_str(),
                                  vi_rt::is_walking() ? " (walking)" : "", guests);
                else
                    std::snprintf(sb, sizeof(sb), "%s%s", cat[static_cast<size_t>(idx)].label.c_str(),
                                  vi_rt::is_walking() ? " (walking)" : "");
            } else {
                std::snprintf(sb, sizeof(sb), "NPC Sync: %d dancing", guests);
            }
            draw_pill(f->width * 0.5f, f->height - 46.0f, sb, 17.0f,
                      rgba(0.04f, 0.06f, 0.11f, 0.78f), rgba(0.95f, 0.97f, 1.0f, 0.96f),
                      16.0f, 7.0f, 10.0f, rgba(1, 1, 1, 0.18f));
        }
    }

    if (!g_open && g_open_t <= 0.005f) return;
    if (vi_rt::settings().classic_wheel)
        draw_classic(f);
    else
        draw_fortnite(f);
}

} // namespace

bool init(const KeroseneApiV1* api)
{
    g_api = api;
    g_open = false;
    g_hud_visible = false;
    g_open_t = 0.0f;
    g_page = 0;
    g_slot = -1;
    g_prewarm_stage = 0;
    g_prewarm_base_idx = 0;
    g_prewarm_icons.clear();
    const auto& cat = vi_rt::catalog();
    for (size_t i = 0; i < cat.size(); ++i)
        g_prewarm_icons.push_back(static_cast<int>(i));

    if (api && KEROSENE_API_HAS(api, hud_create)) {
        KeroHudDescV1 d = {sizeof(d)};
        d.id = "emote_wheel";
        d.name = "VI Emotes Wheel";
        d.description = "Radial Fortnite & Classic emote picker.";
        d.width = 1920.0f;
        d.height = 1080.0f;
        d.anchor = KEROSENE_ANCHOR_TOP_LEFT;
        d.redraw_hz = 0.0f;
        d.flags = KEROSENE_HUD_FULLSCREEN | KEROSENE_HUD_HIDE_IN_MENU;
        d.draw = &on_hud_draw;
        g_hud = api->hud_create(api->context, &d);
        if (g_hud) api->hud_set_visible(api->context, g_hud, 0);
    }
    return true;
}

void shutdown()
{
    if (g_open && vi_rt::settings().slow_wheel)
        vi_nat::set_time_scale(1.0f);
    g_open = false;
    vi_pose::set_wheel_gate(false, false);
    release_all_textures();
    if (g_api && g_hud && KEROSENE_API_HAS(g_api, hud_remove)) {
        g_api->hud_remove(g_api->context, g_hud);
        g_hud = 0;
    }
    g_api = nullptr;
}

bool is_open() { return g_open; }

void set_hotkey_open(bool down)
{
    if (down) {
        g_wheel_vk = detect_held_hotkey_vk(g_wheel_vk);
        g_hotkey_down = true;
        if (!g_open && !vi_rt::is_in_pause_grace() &&
            !(g_api && (g_api->get_state(g_api->context) & KEROSENE_STATE_MENU_OPEN)))
            open_wheel(true);
    } else {
        // InputGate blocks Kerosene.asi's GetAsyncKeyState while the wheel is open: ignore fake UP while held!
        if (vk_down(g_wheel_vk)) return;
        g_hotkey_down = false;
        if (g_open && !g_pad_hold_down)
            close_wheel(true);
    }
}

void tick(double dt)
{
    if (!g_api) return;
    void* c = g_api->context;
    const float fdt = static_cast<float>(std::clamp(dt, 0.0, 0.05));
    const bool kero_menu = (g_api->get_state(c) & KEROSENE_STATE_MENU_OPEN) != 0;

    // Background pre-warm (1 PNG every 3 ticks, only when idle -> zero init/open/emote stutters)
    if (!g_open && !vi_rt::is_emoting() && g_prewarm_stage < 2)
        prewarm_step();

    // Pause / resume grace (exact vi_emotes.luau lines 4164-4182)
    if (vi_rt::is_in_pause_grace()) {
        if (g_open) { g_cancelled = true; close_wheel(false); }
        g_hotkey_down = false;
        g_pad_hold_down = false;
        g_pad_hold_t = 0.0;
        g_combo_guard = false;
        return;
    }

    // Close wheel if Kerosene menu opened or gameplay blocked (shop/cutscene/death/vehicle)
    if (g_open && (kero_menu || vi_rt::is_wheel_blocked())) {
        g_cancelled = true;
        close_wheel(false);
    }

    // Direct Win32 keyboard hold key + Y party toggle (100% immune to InputGate)
    const bool kb_wheel_down = vk_down(g_wheel_vk);
    if (!kero_menu) {
        if (!g_open && !g_release_wait && kb_wheel_down && !g_vk_prev[g_wheel_vk]) {
            g_hotkey_down = true;
            open_wheel(true);
        } else if (g_hotkey_down && !kb_wheel_down) {
            g_hotkey_down = false;
            if (g_open && !g_pad_hold_down)
                close_wheel(true);
        }
        if (!g_open && g_wheel_vk != 'Y' && vk_pressed('Y') && !vi_rt::is_wheel_blocked())
            vi_rt::toggle_party_mode();
    } else {
        g_hotkey_down = false;
    }

    // Fast direct pad read (minimal work when wheel is closed; full buttons/sticks only when open or in release_wait!)
    const bool need_full_pad = g_open || g_release_wait;
    const DirectPadState dpad = read_direct_pad(need_full_pad);

    // Only touch GTA VI PAD:: natives when direct pad is NOT connected (zero idle native overhead!)
    const bool use_nat_pad = !dpad.connected;
    const bool dleft = dpad.dleft || (use_nat_pad && any_ctrl_pressed(kBtnDLeft));
    PadEdgeState cur{};
    cur.lb = dpad.lb || (use_nat_pad && any_ctrl_pressed(kBtnLB));
    cur.rb = dpad.rb || (use_nat_pad && any_ctrl_pressed(kBtnRB));
    float rx = 0.0f, ry = 0.0f;
    if (need_full_pad) {
        cur.a  = dpad.a  || (use_nat_pad && any_ctrl_pressed(kBtnA));
        cur.b  = dpad.b  || (use_nat_pad && any_ctrl_pressed(kBtnB));
        cur.x  = dpad.x  || (use_nat_pad && any_ctrl_pressed(kBtnX));
        cur.y  = dpad.y  || (use_nat_pad && any_ctrl_pressed(kBtnY));
        cur.lt = dpad.lt || (use_nat_pad && (any_ctrl_pressed(kBtnLT) || any_trig_down(kTrigLT)));
        cur.rt = dpad.rt || (use_nat_pad && (any_ctrl_pressed(kBtnRT) || any_trig_down(kTrigRT)));
        rx = dpad.rx;
        ry = dpad.ry;
        if (use_nat_pad) {
            if (std::fabs(rx) < 0.08f) {
                const float gx = read_game_axis(kAxisRX, false);
                if (std::fabs(gx) > std::fabs(rx)) rx = gx;
            }
            if (std::fabs(ry) < 0.08f) {
                const float gy = read_game_axis(kAxisRY, true);
                if (std::fabs(gy) > std::fabs(ry)) ry = gy;
            }
        }
    }

    const bool any_wheel_btn = dleft || kb_wheel_down || cur.lb || cur.rb || cur.b || cur.x || cur.y;
    if (!g_open && g_release_wait && !any_wheel_btn) {
        g_release_wait = false;
        vi_pose::set_wheel_gate_hold(false);
    }

    if (!kero_menu) {
        const bool shoulder_mod = cur.rb || cur.lb;
        if (!g_open) {
            if (!dleft) {
                if (g_pad_hold_down) {
                    if (!g_combo_guard && g_pad_hold_t < 0.16 && vi_rt::settings().quick_tap_emote && !vi_rt::is_wheel_blocked())
                        vi_rt::play_last_or_first();
                    g_pad_hold_down = false;
                    g_pad_hold_t = 0.0;
                }
                g_combo_guard = false;
            } else if (!g_release_wait) {
                if (!g_pad_hold_down) {
                    g_pad_hold_down = true;
                    g_pad_hold_t = 0.0;
                    g_combo_guard = shoulder_mod; // e.g. R1 + D-Pad Left opens Kerosene, L1 + D-Pad Left opens VISE
                }
                if (shoulder_mod) g_combo_guard = true;
                if (!g_combo_guard) {
                    g_pad_hold_t += dt;
                    if (g_pad_hold_t >= 0.16)
                        open_wheel(dpad.dleft);
                }
            }
        } else {
            // Instant 0ms release commit on pad (no artificial delay!)
            if (g_pad_hold_down && !dleft) {
                g_pad_hold_down = false;
                g_pad_hold_t = 0.0;
                if (!g_hotkey_down) close_wheel(true);
            }
        }
    } else {
        g_pad_hold_down = false;
        g_pad_hold_t = 0.0;
        g_combo_guard = false;
    }

    // While wheel is actively open:
    // - InputGate blocks Kerosene / Menyoo / vise-menu / ViceHook
    // - input_capture blocks GTA VI's GameInput cleanly (weapon wheel, L1 quick-draw, cover, camera)
    // - PAD::DISABLE_CONTROL_ACTION acts as double belt-and-suspenders
    if (g_open) {
        if (KEROSENE_API_HAS(g_api, input_capture)) {
            const uint32_t cap_mask = (g_pad_direct_opened || g_hotkey_down)
                ? (KEROSENE_CAPTURE_PAD | KEROSENE_CAPTURE_KEYBOARD | KEROSENE_CAPTURE_MOUSE)
                : (KEROSENE_CAPTURE_KEYBOARD | KEROSENE_CAPTURE_MOUSE);
            g_api->input_capture(c, cap_mask);
        }
        for (uint32_t ctrl : kWheelGraceBlock) vi_nat::disable_control(ctrl);
        for (uint32_t ctrl : kWheelCamBlock) vi_nat::disable_control(ctrl);

        // Right stick wedge selection — exact VISE vi_emotes.luau deadzone (r^2 > 0.36, mag > 0.60)
        // eliminates stick spring-back jumps to the opposite wedge on release!
        const float r2 = rx * rx + ry * ry;
        const auto& pages = vi_rt::wheel_pages();
        const int page_n = (g_page >= 0 && g_page < static_cast<int>(pages.size()))
                               ? static_cast<int>(pages[static_cast<size_t>(g_page)].emote_indices.size())
                               : 0;
        if (r2 > 0.36f && page_n > 0) {
            float ang = std::atan2(rx, ry); // 0 at top, clockwise
            if (ang < 0.0f) ang += 2.0f * kPi;
            const int ns = static_cast<int>(std::floor((ang + kPi / static_cast<float>(kSlots)) / (2.0f * kPi / static_cast<float>(kSlots)))) % kSlots;
            if (ns < page_n && ns != g_slot) {
                g_slot = ns;
                vi_rt::play_ui_sfx("tick");
            }
        }

        // Page switch (L1/R1 or L2/R2)
        if (vi_rt::settings().bumpers_page) {
            if (cur.lb && !g_pad_prev.lb) step_page(-1);
            if (cur.rb && !g_pad_prev.rb) step_page(1);
        } else {
            if (cur.lt && !g_pad_prev.lt) step_page(-1);
            if (cur.rt && !g_pad_prev.rt) step_page(1);
        }

        if (cur.b && !g_pad_prev.b) { g_cancelled = true; close_wheel(false); }
        else if (cur.a && !g_pad_prev.a) { close_wheel(true); }
        else if (cur.y && !g_pad_prev.y) { vi_rt::toggle_party_mode(); }
        else if (cur.x && !g_pad_prev.x) { vi_rt::reset_unstuck(); g_cancelled = true; close_wheel(false); }

        // Direct Win32 keyboard input (1..8, 0/Esc cancel, ,/. or PgUp/PgDn page, P/Y party, R reset)
        if (g_open) {
            for (int k = 0; k < kSlots; ++k) {
                if (vk_pressed('1' + k)) {
                    g_slot = k;
                    close_wheel(true);
                    break;
                }
            }
            if (g_open) {
                if (vk_pressed('0') || vk_pressed(VK_ESCAPE)) {
                    g_cancelled = true;
                    close_wheel(false);
                } else if (vk_pressed(VK_OEM_COMMA) || vk_pressed(VK_PRIOR)) {
                    step_page(-1);
                } else if (vk_pressed(VK_OEM_PERIOD) || vk_pressed(VK_NEXT)) {
                    step_page(1);
                } else if (vk_pressed('P') || vk_pressed('Y')) {
                    vi_rt::toggle_party_mode();
                } else if (vk_pressed('R')) {
                    vi_rt::reset_unstuck();
                    g_cancelled = true;
                    close_wheel(false);
                }
            }
        }

        // Mouse wheel paging & hover selection (only after cursor actually moves since wheel opened!)
        if (g_open && KEROSENE_API_HAS(g_api, mouse_state)) {
            KeroMouseStateV1 ms = {sizeof(ms)};
            if (g_api->mouse_state(c, &ms) == KEROSENE_OK && ms.inside) {
                if (!g_mouse_anchor_set) {
                    g_mouse_anchor_set = true;
                    g_mouse_x0 = ms.x;
                    g_mouse_y0 = ms.y;
                } else if (!g_mouse_moved) {
                    const float dx = ms.x - g_mouse_x0;
                    const float dy = ms.y - g_mouse_y0;
                    if (dx * dx + dy * dy > 0.00008f) g_mouse_moved = true;
                }
                if (ms.wheel > 0.1f) step_page(-1);
                else if (ms.wheel < -0.1f) step_page(1);
                if (g_mouse_moved) {
                    const float mx = ms.x - 0.5f;
                    const float my = 0.5f - ms.y;
                    if (mx * mx + my * my > 0.008f) {
                        float ang = std::atan2(mx, my);
                        if (ang < 0.0f) ang += 2.0f * kPi;
                        const int ns = static_cast<int>(std::floor((ang + kPi / static_cast<float>(kSlots)) / (2.0f * kPi / static_cast<float>(kSlots)))) % kSlots;
                        if (ns != g_slot) {
                            g_slot = ns;
                            vi_rt::play_ui_sfx("tick");
                        }
                    }
                }
                if ((ms.pressed & KEROSENE_MOUSE_LEFT) || vk_pressed(VK_LBUTTON)) close_wheel(true);
                else if ((ms.pressed & KEROSENE_MOUSE_RIGHT) || vk_pressed(VK_RBUTTON)) { g_cancelled = true; close_wheel(false); }
            }
        }
    } else if (g_grace_t > 0.0 || g_release_wait) {
        // Post-close release grace: NEVER call input_capture(PAD) here so walking & camera have 0ms delay!
        // Only suppress weapon wheel / L1 / R1 / melee taps until buttons settle.
        if (g_grace_t > 0.0) g_grace_t = std::max(0.0, g_grace_t - dt);
        for (uint32_t ctrl : kWheelGraceBlock) vi_nat::disable_control(ctrl);
    }
    g_pad_prev = cur;

    const int tracked_vks[] = {g_wheel_vk, '0', '1', '2', '3', '4', '5', '6', '7', '8', 'P', 'Y', 'R',
                               VK_ESCAPE, VK_OEM_COMMA, VK_OEM_PERIOD, VK_PRIOR, VK_NEXT, VK_LBUTTON, VK_RBUTTON};
    for (int vk : tracked_vks) {
        if (vk > 0 && vk < 256) g_vk_prev[vk] = vk_down(vk);
    }

    // Fortnite WidgetAnimation curves (Intro 0.25s, Outro 0.05s, UpdateSegment 0.15s, EntryActive 0.15s)
    if (g_open) g_open_t = std::min(1.0f, g_open_t + fdt / 0.25f);
    else g_open_t = std::max(0.0f, g_open_t - fdt / 0.05f);

    if (g_slot != g_last_slot) { g_last_slot = g_slot; g_seg_t = 0.0f; }
    else g_seg_t = std::min(1.0f, g_seg_t + fdt / 0.15f);

    g_page_t = std::min(1.0f, g_page_t + fdt / 0.15f);
    for (int i = 0; i < kSlots; ++i) {
        const float target = (g_slot == i) ? 1.0f : 0.0f;
        if (g_slot_a[i] < target) g_slot_a[i] = std::min(target, g_slot_a[i] + fdt / 0.15f);
        else if (g_slot_a[i] > target) g_slot_a[i] = std::max(target, g_slot_a[i] - fdt / 0.12f);
    }

    const bool toast_on = !vi_rt::toast().text.empty() && vi_rt::clock_now() < vi_rt::toast().until_t;
    const bool hud_banner = vi_rt::settings().show_hud && (vi_rt::is_emoting() || vi_rt::party_guest_count() > 0);
    const bool want_vis = g_open || g_open_t > 0.005f || toast_on || hud_banner;
    if (g_hud && want_vis != g_hud_visible) {
        g_hud_visible = want_vis;
        g_api->hud_set_visible(c, g_hud, want_vis ? 1 : 0);
    }
}

void get_move_input(bool& out_fwd, bool& out_other)
{
    out_fwd = false;
    out_other = false;
    if (vk_down('W')) out_fwd = true;
    if (vk_down('A') || vk_down('S') || vk_down('D') || vk_down(VK_SPACE)) out_other = true;
    const float ls2 = g_last_pad.lx * g_last_pad.lx + g_last_pad.ly * g_last_pad.ly;
    if (ls2 > 0.25f) out_fwd = true;
}

} // namespace vi_wheel
