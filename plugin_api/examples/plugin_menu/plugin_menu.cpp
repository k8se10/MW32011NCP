// plugin_menu -- one in-game settings window for every plugin that speaks mw3ncp_ui_protocol.h.
//
// F8 opens and closes it (plugin_menu.ini can change the key). Mouse: click a page, click a switch or button, click or
// drag a slider. Keyboard: Left / Right change page, Up / Down pick a row, Enter switches it, - and + move a slider,
// Esc closes. While it is open the game gets no presses and the view does not turn.
#include <d3d9.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "fx_common.h"
#include "plugin_ini.h"
#include "mw3ncp_ui_protocol.h"

namespace {

const MW3NCP_PluginAPI* g_api;
const MW3NCP_CoreAPI* g_core;
fx::Ini g_ini;
fx::Frame g_frame;

constexpr int kMaxSections = 24;
MW3NCP_UiSection g_sections[kMaxSections];
int g_sectionCount;
bool g_open;
int g_openKey = VK_F8;
int g_page, g_row, g_drag = -1;
bool g_wasLeft, g_hadFocus, g_escDown;
float g_lastQuery, g_lastIni;

// ---- text: the printable ASCII range rendered once with GDI into a texture ------------------------------------------
constexpr int kAtlasW = 512, kAtlasH = 256, kCellH = 32;
struct Glyph { int x, y, w; };
Glyph g_glyphs[96];
IDirect3DTexture9* g_font;

bool BuildFont(IDirect3DDevice9* dev)
{
    if (g_font) return true;
    HDC dc = CreateCompatibleDC(nullptr);
    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = kAtlasW;
    info.bmiHeader.biHeight = -kAtlasH;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    HFONT font = CreateFontA(-24, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, ANSI_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0,
                             "Segoe UI");
    bool ok = dc && bitmap && font;
    if (ok) {
        HGDIOBJ oldBitmap = SelectObject(dc, bitmap), oldFont = SelectObject(dc, font);
        SetTextColor(dc, RGB(255, 255, 255));
        SetBkMode(dc, TRANSPARENT);
        int x = 2, y = 0;
        for (int i = 0; i < 95; ++i) {
            const char c = static_cast<char>(32 + i);
            SIZE size = {};
            GetTextExtentPoint32A(dc, &c, 1, &size);
            if (x + size.cx + 2 > kAtlasW) { x = 2; y += kCellH; }
            TextOutA(dc, x, y, &c, 1);
            g_glyphs[i] = { x, y, static_cast<int>(size.cx) };
            x += size.cx + 3;
        }
        GdiFlush();
        ok = SUCCEEDED(dev->CreateTexture(kAtlasW, kAtlasH, 1, D3DUSAGE_DYNAMIC, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT,
                                          &g_font, nullptr));
        D3DLOCKED_RECT locked = {};
        if (ok && SUCCEEDED(g_font->LockRect(0, &locked, nullptr, D3DLOCK_DISCARD))) {
            for (int row = 0; row < kAtlasH; ++row) {
                const DWORD* from = static_cast<const DWORD*>(bits) + row * kAtlasW;
                DWORD* to = reinterpret_cast<DWORD*>(static_cast<char*>(locked.pBits) + row * locked.Pitch);
                for (int col = 0; col < kAtlasW; ++col) to[col] = ((from[col] & 0xFF) << 24) | 0x00FFFFFFu;
            }
            g_font->UnlockRect(0);
        }
        SelectObject(dc, oldBitmap);
        SelectObject(dc, oldFont);
    }
    if (font) DeleteObject(font);
    if (bitmap) DeleteObject(bitmap);
    if (dc) DeleteDC(dc);
    return ok;
}

struct Vertex { float x, y, z, rhw; DWORD color; float u, v; };

void Quad(IDirect3DDevice9* dev, float x, float y, float w, float h, DWORD color, IDirect3DTexture9* texture = nullptr,
          float u0 = 0, float v0 = 0, float u1 = 0, float v1 = 0)
{
    x -= 0.5f;
    y -= 0.5f;
    const Vertex q[4] = { { x, y, 0, 1, color, u0, v0 }, { x + w, y, 0, 1, color, u1, v0 },
                          { x, y + h, 0, 1, color, u0, v1 }, { x + w, y + h, 0, 1, color, u1, v1 } };
    dev->SetTexture(0, texture);
    dev->SetTextureStageState(0, D3DTSS_COLOROP, texture ? D3DTOP_MODULATE : D3DTOP_SELECTARG2);
    dev->SetTextureStageState(0, D3DTSS_ALPHAOP, texture ? D3DTOP_MODULATE : D3DTOP_SELECTARG2);
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(Vertex));
}

void Text(IDirect3DDevice9* dev, float x, float y, float scale, DWORD color, const char* text)
{
    for (; *text; ++text) {
        const int i = static_cast<unsigned char>(*text) - 32;
        if (i < 0 || i >= 95) continue;
        const Glyph& g = g_glyphs[i];
        Quad(dev, floorf(x), floorf(y), g.w * scale, kCellH * scale, color, g_font, g.x / float(kAtlasW),
             g.y / float(kAtlasH), (g.x + g.w) / float(kAtlasW), (g.y + kCellH) / float(kAtlasH));
        x += g.w * scale;
    }
}

// ---- the sections plugins send ----------------------------------------------------------------------------------------

void OnSection(const char*, const void* data, unsigned int size, const char*)
{
    if (size != sizeof(MW3NCP_UiSection)) return;
    MW3NCP_UiSection s = *static_cast<const MW3NCP_UiSection*>(data);
    s.plugin[sizeof(s.plugin) - 1] = 0;
    s.title[sizeof(s.title) - 1] = 0;
    s.count = s.count < 0 ? 0 : s.count > MW3NCP_UI_MAX_ITEMS ? MW3NCP_UI_MAX_ITEMS : s.count;
    for (int i = 0; i < s.count; ++i) {
        s.items[i].key[sizeof(s.items[i].key) - 1] = 0;
        s.items[i].label[sizeof(s.items[i].label) - 1] = 0;
    }
    int at = 0;
    while (at < g_sectionCount && (strcmp(g_sections[at].plugin, s.plugin) || strcmp(g_sections[at].title, s.title)))
        ++at;
    if (at == kMaxSections) return;
    g_sections[at] = s;
    if (at == g_sectionCount) ++g_sectionCount;
}

void Query() { g_core->PluginMessagePublish(MW3NCP_UI_QUERY, nullptr, 0); }

void Send(const MW3NCP_UiSection& s, MW3NCP_UiItem& item, int value)
{
    MW3NCP_UiSet set = {};
    strcpy_s(set.plugin, s.plugin);
    strcpy_s(set.key, item.key);
    set.value = value;
    item.value = value;
    g_core->PluginMessagePublish(MW3NCP_UI_SET, &set, sizeof(set));
}

void Activate(const MW3NCP_UiSection& s, MW3NCP_UiItem& item)
{
    if (item.type == MW3NCP_UI_TOGGLE) Send(s, item, item.value ? 0 : 1);
    else if (item.type == MW3NCP_UI_BUTTON) Send(s, item, 1);
}

void Nudge(const MW3NCP_UiSection& s, MW3NCP_UiItem& item, int direction)
{
    if (item.type != MW3NCP_UI_SLIDER) return;
    int value = item.value + direction * (item.step > 0 ? item.step : 1);
    value = value < item.minimum ? item.minimum : value > item.maximum ? item.maximum : value;
    if (value != item.value) Send(s, item, value);
}

void SetOpen(bool open)
{
    if (open == g_open) return;
    g_open = open;
    g_drag = -1;
    g_wasLeft = true; // a button already down does not count as a click
    g_hadFocus = g_escDown = false;
    g_core->SetUiCapture(open ? 1 : 0);
    if (open) {
        g_sectionCount = 0;
        Query();
        g_lastQuery = fx::Seconds();
    }
}

// Pressed now and not last frame; only while the game window has focus.
bool Key(int vk)
{
    static bool down[256];
    bool was = down[vk & 255];
    const bool pressed = fx::KeyPressed(g_api, vk, was);
    down[vk & 255] = was;
    return pressed;
}

// Another plugin (or a test) can open and close the menu.
void OnOpen(const char*, const void* data, unsigned int size, const char*)
{
    if (size == sizeof(int)) SetOpen(*static_cast<const int*>(data) != 0);
}

// ---- layout and drawing -------------------------------------------------------------------------------------------------

void Draw(IDirect3DDevice9* dev, float width, float height)
{
    const float u = height / 1080.0f; // 1 unit = 1 pixel at 1080p
    const float panelW = 900 * u, panelH = 760 * u;
    const float x = (width - panelW) * 0.5f, y = (height - panelH) * 0.5f;
    const float tabW = 240 * u, rowH = 34 * u, top = y + 64 * u;

    float mx = -1, my = -1;
    bool left = false, click = false;
    int wheel = 0;
    MW3NCP_UiMouse mouse = {};
    if (g_core->GetUiMouse(&mouse) && mouse.width > 0 && mouse.height > 0) {
        mx = mouse.x * width / mouse.width;
        my = mouse.y * height / mouse.height;
        left = mouse.leftDown != 0;
        click = left && !g_wasLeft;
        wheel = mouse.wheel;
    }
    g_wasLeft = left;
    if (!left) g_drag = -1;
    auto over = [&](float rx, float ry, float rw, float rh) {
        return mx >= rx && mx < rx + rw && my >= ry && my < ry + rh;
    };

    Quad(dev, 0, 0, width, height, 0x60000000);
    Quad(dev, x, y, panelW, panelH, 0xF0121418);
    Quad(dev, x, y, panelW, 50 * u, 0xFF1E232B);
    Quad(dev, x, y + 50 * u, panelW, 2 * u, 0xFF3FA9F5);
    Text(dev, x + 18 * u, y + 9 * u, u, 0xFFFFFFFF, "PLUGINS");
    Text(dev, x + panelW - 390 * u, y + 13 * u, 0.75f * u, 0xFF8A93A0, "F8 / Esc close   arrows, Enter, - and +");

    if (g_page >= g_sectionCount) g_page = 0;
    for (int i = 0; i < g_sectionCount; ++i) {
        const float ty = top + i * rowH;
        const bool hover = over(x, ty, tabW, rowH);
        if (i == g_page || hover) Quad(dev, x, ty, tabW, rowH, i == g_page ? 0xFF26303D : 0xFF1B2028);
        if (i == g_page) Quad(dev, x, ty, 4 * u, rowH, 0xFF3FA9F5);
        Text(dev, x + 16 * u, ty + 4 * u, 0.82f * u, i == g_page ? 0xFFFFFFFF : 0xFFAEB6C2, g_sections[i].title);
        if (hover && click) { g_page = i; g_row = 0; }
    }
    Quad(dev, x + tabW, y + 52 * u, 1 * u, panelH - 52 * u, 0xFF2A313C);

    if (!g_sectionCount) {
        Text(dev, x + tabW + 24 * u, top, 0.82f * u, 0xFFAEB6C2, "No plugin has offered any settings.");
        return;
    }
    MW3NCP_UiSection& s = g_sections[g_page];
    const float left0 = x + tabW + 14 * u, rowW = panelW - tabW - 28 * u;
    if (s.count) {
        if (wheel) g_row -= wheel;
        g_row = g_row < 0 ? 0 : g_row >= s.count ? s.count - 1 : g_row;
    }
    const int visible = static_cast<int>((panelH - 80 * u) / rowH);
    const int first = g_row >= visible ? g_row - visible + 1 : 0;
    for (int i = first; i < s.count && i < first + visible; ++i) {
        MW3NCP_UiItem& item = s.items[i];
        const float ry = top + (i - first) * rowH;
        const bool hover = over(left0, ry, rowW, rowH);
        if (i == g_row) Quad(dev, left0, ry, rowW, rowH - 2 * u, 0xFF232A35);
        else if (hover) Quad(dev, left0, ry, rowW, rowH - 2 * u, 0xFF1A1F27);
        if (hover && click) g_row = i;
        if (item.type == MW3NCP_UI_BUTTON) {
            Quad(dev, left0 + 8 * u, ry + 3 * u, rowW - 16 * u, rowH - 8 * u, hover ? 0xFF2F6E9E : 0xFF28506F);
            Text(dev, left0 + 20 * u, ry + 4 * u, 0.82f * u, 0xFFFFFFFF, item.label);
            if (hover && click) Activate(s, item);
            continue;
        }
        Text(dev, left0 + 12 * u, ry + 4 * u, 0.82f * u, 0xFFE4E8EE, item.label);
        if (item.type == MW3NCP_UI_TOGGLE) {
            const float sw = 54 * u, sx = left0 + rowW - sw - 12 * u;
            Quad(dev, sx, ry + 6 * u, sw, 20 * u, item.value ? 0xFF2E9E5B : 0xFF3A4150);
            Quad(dev, sx + (item.value ? sw - 20 * u : 2 * u), ry + 8 * u, 18 * u, 16 * u, 0xFFFFFFFF);
            if (hover && click) Activate(s, item);
        } else {
            const float bw = 220 * u, bx = left0 + rowW - bw - 70 * u;
            const float range = static_cast<float>(item.maximum - item.minimum);
            if (click && over(bx - 8 * u, ry, bw + 16 * u, rowH)) g_drag = i;
            if (g_drag == i && range > 0) {
                float t = (mx - bx) / bw;
                t = t < 0 ? 0 : t > 1 ? 1 : t;
                const int step = item.step > 0 ? item.step : 1;
                int value = item.minimum + static_cast<int>(t * range / step + 0.5f) * step;
                value = value > item.maximum ? item.maximum : value;
                if (value != item.value) Send(s, item, value);
            }
            const float t = range > 0 ? (item.value - item.minimum) / range : 0.0f;
            Quad(dev, bx, ry + 13 * u, bw, 6 * u, 0xFF3A4150);
            Quad(dev, bx, ry + 13 * u, bw * t, 6 * u, 0xFF3FA9F5);
            Quad(dev, bx + bw * t - 5 * u, ry + 7 * u, 10 * u, 18 * u, 0xFFFFFFFF);
            char value[16];
            sprintf_s(value, sizeof(value), "%d", item.value);
            Text(dev, bx + bw + 18 * u, ry + 4 * u, 0.82f * u, 0xFFE4E8EE, value);
        }
    }
    if (mx >= 0) { // the game's cursor is hidden in a level, so draw one
        Quad(dev, mx - 1, my - 1, 13 * u + 2, 5 * u + 2, 0xFF000000);
        Quad(dev, mx - 1, my - 1, 5 * u + 2, 13 * u + 2, 0xFF000000);
        Quad(dev, mx, my, 13 * u, 5 * u, 0xFFFFFFFF);
        Quad(dev, mx, my, 5 * u, 13 * u, 0xFFFFFFFF);
    }
}

void OnFrame(void* device)
{
    IDirect3DDevice9* dev = static_cast<IDirect3DDevice9*>(device);
    const float now = fx::Seconds();
    if (now - g_lastIni > 1.0f) {
        g_lastIni = now;
        if (g_ini.Changed()) g_openKey = g_ini.Get("Menu", "Key", VK_F8) & 255;
    }
    if (Key(g_openKey)) SetOpen(!g_open);
    if (!g_open) return;
    g_core->SetUiCapture(1); // renewed every frame
    const bool focused = GetForegroundWindow() == static_cast<HWND>(g_api->GetGameWindow());
    if (g_hadFocus && !focused) { SetOpen(false); return; }
    g_hadFocus = focused;
    // Close on release: closing on the press could let the game see the same Esc and open its pause menu.
    const bool esc = focused && (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
    if (g_escDown && !esc) { SetOpen(false); return; }
    g_escDown = esc;
    if (now - g_lastQuery > 0.5f) { g_lastQuery = now; Query(); } // values can change behind the menu's back

    if (g_sectionCount) {
        if (Key(VK_LEFT)) { g_page = (g_page + g_sectionCount - 1) % g_sectionCount; g_row = 0; }
        if (Key(VK_RIGHT)) { g_page = (g_page + 1) % g_sectionCount; g_row = 0; }
        MW3NCP_UiSection& s = g_sections[g_page < g_sectionCount ? g_page : 0];
        if (s.count) {
            if (Key(VK_UP)) g_row = (g_row + s.count - 1) % s.count;
            if (Key(VK_DOWN)) g_row = (g_row + 1) % s.count;
            g_row = g_row >= s.count ? s.count - 1 : g_row;
            if (Key(VK_RETURN)) Activate(s, s.items[g_row]);
            if (Key(VK_OEM_MINUS) || Key(VK_SUBTRACT)) Nudge(s, s.items[g_row], -1);
            if (Key(VK_OEM_PLUS) || Key(VK_ADD)) Nudge(s, s.items[g_row], 1);
        }
    }

    IDirect3DSurface9* target = nullptr;
    if (FAILED(dev->GetRenderTarget(0, &target))) return;
    if (g_frame.Ensure(dev, target, false) && BuildFont(dev)) {
        g_frame.state->Capture();
        fx::Set2DStates(dev, g_frame.width, g_frame.height, true);
        dev->SetPixelShader(nullptr);
        dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
        dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        dev->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
        dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        dev->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
        dev->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0);
        dev->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
        dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        dev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
        dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
        dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        dev->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        dev->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
        Draw(dev, static_cast<float>(g_frame.width), static_cast<float>(g_frame.height));
        dev->SetTexture(0, nullptr);
        g_frame.state->Apply();
    }
    target->Release();
}

void OnDeviceReset(void*)
{
    g_frame.Release();
    fx::SafeRelease(g_font);
}

} // namespace

extern "C" __declspec(dllexport) int MW3NCP_PluginInit(const MW3NCP_PluginAPI* api)
{
    if (!api || api->apiVersion < 2) return 0;
    g_api = api;
    g_core = api->GetCoreApi();
    if (!g_core || g_core->coreApiVersion < 3) {
        api->Log("[plugin_menu] needs NCP's Core API version 3");
        return 0;
    }
    if (g_core->GetGameExecutable() != MW3NCP_GAME_SP) {
        api->Log("[plugin_menu] single player only; not starting");
        return 0;
    }
    g_ini.Open("plugin_menu", "; Virtual-key code that opens the menu. 119 = F8.\n[Menu]\nKey=119\n");
    g_openKey = g_ini.Get("Menu", "Key", VK_F8) & 255;
    g_core->PluginMessageSubscribe(MW3NCP_UI_SECTION, &OnSection);
    g_core->PluginMessageSubscribe(MW3NCP_UI_OPEN, &OnOpen);
    g_core->AddFrameCallback(&OnFrame);
    g_core->AddDeviceResetCallback(&OnDeviceReset);
    g_core->ShowToast("Plugin menu: F8", 5000);
    return 1;
}

extern "C" __declspec(dllexport) void MW3NCP_PluginShutdown(void)
{
    if (!g_core) return;
    g_core->SetUiCapture(0);
    g_core->RemoveFrameCallback(&OnFrame);
    g_core->RemoveDeviceResetCallback(&OnDeviceReset);
    g_core->PluginMessageUnsubscribe(MW3NCP_UI_SECTION, &OnSection);
    g_core->PluginMessageUnsubscribe(MW3NCP_UI_OPEN, &OnOpen);
}
