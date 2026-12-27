// Controller button icons drawn by the engine itself, as part of its own text (x64 iw5sp.exe only).
//
// The engine's text can carry pictures: '^', 0x01, width byte, height byte, name length, material name. The renderer
// looks the name up (one single caller), draws the picture in the line and moves on by its width, and the line-wrap code
// knows about it too. The PC version never uses it and ships no button art. Four small hooks make use of it:
//
//   1. the function that writes the key name for every "[{+activate}]" and "&&1" prompt writes our icon instead
//      (not for the controls options page, which has to go on showing the bound keys);
//   2. the localized-string lookup: the PC strings that have a key typed into them ("Back ^2ESC^7") get the icon in
//      place of the key, and the console's "select" slot next to the focused row, blank on PC, gets its button;
//   3. the material lookup for inline pictures hands out our own materials;
//   4. the text width function, the only one of the text helpers that does not know pictures, learns them.
//
// Our materials are private copies of one of the engine's own with another texture in them. Nothing is registered in the
// engine's asset tables. Every address is found by signature. Research: re_notes/x64_migration/engine_native_draw_x64.md.
#include <windows.h>
#include <d3d9.h>
#include <intrin.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "../third_party/minhook/include/MinHook.h"
#include "engine_glyphs_x64.h"
#include "mod_config.h"
#include "signature_scan.h"

void LogFromController(const char* message);
void* GetLastKnownRenderDevice();
extern "C" bool ShouldDrawGlyphOverlay_Exported();
extern "C" bool IsMainScreenTopmostX64();
extern "C" bool IsSummaryTopmostX64();
bool TryGetMenuGlyphAssetNameForKeyName(const char* keyName, char* outAssetName, size_t outSize);
bool TryGetPickupGlyphAssetName(char* outAssetName, size_t outSize);
extern "C" bool TryGetGlyphAssetNameForCommandX64(const char* command, char* outAssetName, size_t outSize);
extern "C" bool DecodeGlyphIconPixelsX64(const char* assetName, DWORD** outPixels, UINT* outWidth, UINT* outHeight);

namespace {

using BindTextFn = int (*)(int client, const char* command, char* out, int outSize, char onlyOne);
using LocalizeFn = const char* (*)(const char* reference);
using MaterialLookupFn = void* (*)(const char* name, int track);
using TextWidthFn = int (*)(const char* text, int maxChars, void* font, unsigned flags);

BindTextFn g_realBindText = nullptr;
LocalizeFn g_realLocalize = nullptr;
MaterialLookupFn g_realMaterialLookup = nullptr;
TextWidthFn g_realTextWidth = nullptr;
uintptr_t g_controlsPageReturn = 0;
bool g_installed = false;
volatile LONG g_selectDrawnMs = 0;
volatile LONG g_selectAsked = 0, g_selectDrawn = 0; // how often, for the log of development builds
volatile LONG g_readyUpMs = 0;

// ---- the icons -----------------------------------------------------------------------------------------------------

constexpr int kMaxIcons = 64;
constexpr int kNameLength = 8; // of "NCPG0000". The length is itself a byte in the text, so it must not be 9, 10 or 13.

struct Icon {
    char asset[32] = {};
    char name[kNameLength + 1] = {};
    std::vector<std::vector<DWORD>> levels;
    int width = 0, height = 0;
    IDirect3DTexture9* texture = nullptr;
    void* device = nullptr;
    bool made = false, failed = false;
    alignas(16) unsigned char material[0x80] = {};
    alignas(16) unsigned char table[0x40] = {};
    alignas(16) unsigned char image[0x28] = {};
};

SRWLOCK g_iconLock = SRWLOCK_INIT;
Icon g_icons[kMaxIcons];
int g_iconCount = 0;

struct IconLock {
    IconLock() { AcquireSRWLockExclusive(&g_iconLock); }
    ~IconLock() { ReleaseSRWLockExclusive(&g_iconLock); }
};

// Smaller versions of the picture, each half the last. Averaged with alpha taken into account, and see-through dots
// take the colour of what is near them, so no light or dark rim appears where the edge is blended.
void BuildLevels(Icon& icon, const DWORD* source)
{
    struct Dot { float a, r, g, b; };
    int w = icon.width, h = icon.height;
    // The art was cut out of a sheet with a white ground, which left a light ring in its outermost dots. They take the
    // colour of the nearest dot further in; how see-through they are stays.
    std::vector<DWORD> cleaned(source, source + static_cast<size_t>(w) * h);
    const DWORD* pixels = cleaned.data();
    // Only at the outer edge: the letters have see-through dots of their own. Outside is what can be reached from the
    // picture's border without crossing a solid dot.
    std::vector<unsigned char> outside(static_cast<size_t>(w) * h);
    std::vector<int> open;
    const auto reach = [&](int x, int y) {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        const int at = y * w + x;
        if (outside[at] || (source[at] >> 24) >= 0xE0) return;
        outside[at] = 1;
        open.push_back(at);
    };
    for (int x = 0; x < w; ++x) { reach(x, 0); reach(x, h - 1); }
    for (int y = 0; y < h; ++y) { reach(0, y); reach(w - 1, y); }
    while (!open.empty()) {
        const int at = open.back();
        open.pop_back();
        reach(at % w - 1, at / w); reach(at % w + 1, at / w); reach(at % w, at / w - 1); reach(at % w, at / w + 1);
    }
    const auto inside = [&](int x, int y) {
        for (int dy = -2; dy <= 2; ++dy) {
            for (int dx = -2; dx <= 2; ++dx) {
                const int sx = x + dx, sy = y + dy;
                if (sx < 0 || sy < 0 || sx >= w || sy >= h || outside[static_cast<size_t>(sy) * w + sx]) return false;
            }
        }
        return true;
    };
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            DWORD& dot = cleaned[static_cast<size_t>(y) * w + x];
            if ((dot >> 24) == 0 || inside(x, y)) continue;
            int nearest = 50;
            for (int dy = -5; dy <= 5; ++dy) {
                for (int dx = -5; dx <= 5; ++dx) {
                    const int sx = x + dx, sy = y + dy, away = dx * dx + dy * dy;
                    if (away >= nearest || sx < 0 || sy < 0 || sx >= w || sy >= h || !inside(sx, sy)) continue;
                    nearest = away;
                    dot = (dot & 0xFF000000) | (source[static_cast<size_t>(sy) * w + sx] & 0xFFFFFF);
                }
            }
        }
    }
    std::vector<std::vector<Dot>> sums;
    std::vector<Dot> base(static_cast<size_t>(w) * h);
    for (size_t i = 0; i < base.size(); ++i) {
        const DWORD p = pixels[i];
        const float a = static_cast<float>(p >> 24);
        base[i] = { a, ((p >> 16) & 0xFF) * a, ((p >> 8) & 0xFF) * a, (p & 0xFF) * a };
    }
    sums.push_back(std::move(base));
    std::vector<SIZE> sizes{ { w, h } };
    while (w > 1 || h > 1) {
        const std::vector<Dot>& from = sums.back();
        const int nw = w > 1 ? w / 2 : 1, nh = h > 1 ? h / 2 : 1;
        std::vector<Dot> to(static_cast<size_t>(nw) * nh);
        for (int y = 0; y < nh; ++y) {
            for (int x = 0; x < nw; ++x) {
                Dot sum = {};
                for (int k = 0; k < 4; ++k) {
                    const int fx = x * 2 + (k & 1), fy = y * 2 + (k >> 1);
                    const Dot& d = from[static_cast<size_t>(fy < h ? fy : h - 1) * w + (fx < w ? fx : w - 1)];
                    sum.a += d.a; sum.r += d.r; sum.g += d.g; sum.b += d.b;
                }
                to[static_cast<size_t>(y) * nw + x] = { sum.a / 4, sum.r / 4, sum.g / 4, sum.b / 4 };
            }
        }
        sums.push_back(std::move(to));
        w = nw; h = nh;
        sizes.push_back({ w, h });
    }
    icon.levels.assign(sums.size(), {});
    for (size_t level = sums.size(); level-- > 0;) {
        const SIZE size = sizes[level];
        icon.levels[level].resize(sums[level].size());
        for (int y = 0; y < size.cy; ++y) {
            for (int x = 0; x < size.cx; ++x) {
                const size_t at = static_cast<size_t>(y) * size.cx + x;
                const Dot& d = sums[level][at];
                DWORD colour = 0xFFFFFF;
                if (d.a > 0.5f) {
                    const auto part = [&d](float v) { const float c = v / d.a + 0.5f; return static_cast<DWORD>(c > 255.0f ? 255.0f : c); };
                    colour = part(d.r) << 16 | part(d.g) << 8 | part(d.b);
                } else if (level + 1 < sums.size()) {
                    const SIZE next = sizes[level + 1];
                    const int nx = x / 2 < next.cx ? x / 2 : next.cx - 1, ny = y / 2 < next.cy ? y / 2 : next.cy - 1;
                    colour = icon.levels[level + 1][static_cast<size_t>(ny) * next.cx + nx] & 0xFFFFFF;
                }
                icon.levels[level][at] = static_cast<DWORD>(d.a + 0.5f) << 24 | colour;
            }
        }
    }
}

// The icon for an asset name, read from this DLL the first time. Null if there is no such picture. Lock held.
Icon* FindIcon(const char* asset)
{
    for (int i = 0; i < g_iconCount; ++i) {
        if (strcmp(g_icons[i].asset, asset) == 0) return g_icons[i].failed ? nullptr : &g_icons[i];
    }
    if (g_iconCount >= kMaxIcons) return nullptr;
    Icon& icon = g_icons[g_iconCount];
    strncpy_s(icon.asset, asset, _TRUNCATE);
    sprintf_s(icon.name, "NCPG%04d", g_iconCount);
    ++g_iconCount;
    DWORD* pixels = nullptr;
    UINT w = 0, h = 0;
    if (!DecodeGlyphIconPixelsX64(asset, &pixels, &w, &h) || !pixels) {
        icon.failed = true;
        return nullptr;
    }
    icon.width = static_cast<int>(w);
    icon.height = static_cast<int>(h);
    BuildLevels(icon, pixels);
    delete[] pixels;
    return &icon;
}

bool MakeTexture(Icon& icon, IDirect3DDevice9* device)
{
    IDirect3DTexture9* texture = nullptr;
    const UINT levels = static_cast<UINT>(icon.levels.size());
    if (FAILED(device->CreateTexture(icon.width, icon.height, levels, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &texture, nullptr))) return false;
    for (UINT level = 0; level < levels; ++level) {
        D3DSURFACE_DESC desc = {};
        D3DLOCKED_RECT locked = {};
        if (FAILED(texture->GetLevelDesc(level, &desc)) || FAILED(texture->LockRect(level, &locked, nullptr, 0))) {
            texture->Release();
            return false;
        }
        for (UINT y = 0; y < desc.Height; ++y) {
            memcpy(static_cast<unsigned char*>(locked.pBits) + static_cast<size_t>(y) * locked.Pitch,
                   &icon.levels[level][static_cast<size_t>(y) * desc.Width], desc.Width * sizeof(DWORD));
        }
        texture->UnlockRect(level);
    }
    icon.texture = texture;
    icon.device = device;
    return true;
}

// The engine's material by that name, or null: an unknown name gives its default material, which has another name.
const unsigned char* EngineMaterial(const char* name)
{
    const unsigned char* material = static_cast<const unsigned char*>(g_realMaterialLookup(name, 7));
    if (!material) return nullptr;
    const char* has = *reinterpret_cast<const char* const*>(material);
    if (!has) return nullptr;
    return strcmp(has[0] == ',' ? has + 1 : has, name) == 0 ? material : nullptr;
}

// Our copy of one of the engine's 2D materials, with our texture. Called where the engine draws text, on its thread.
void* IconMaterial(Icon& icon)
{
    IDirect3DDevice9* device = static_cast<IDirect3DDevice9*>(GetLastKnownRenderDevice());
    if (!device) return nullptr;
    if ((!icon.texture || icon.device != device) && !MakeTexture(icon, device)) return nullptr;
    if (!icon.made) {
        const unsigned char* like = EngineMaterial("ui_cursor");
        if (!like) like = EngineMaterial("white");
        if (!like) return nullptr;
        const int textures = like[0x56];
        const unsigned char* table = *reinterpret_cast<const unsigned char* const*>(like + 0x68);
        if (textures < 1 || textures > 4 || !table) return nullptr;
        const unsigned char* image = *reinterpret_cast<const unsigned char* const*>(table + 8);
        if (!image) return nullptr;
        memcpy(icon.material, like, sizeof(icon.material));
        memcpy(icon.table, table, static_cast<size_t>(textures) * 16);
        memcpy(icon.image, image, sizeof(icon.image));
        icon.image[0x0B] &= static_cast<unsigned char>(~0x10); // not one the engine streams
        const unsigned short w = static_cast<unsigned short>(icon.width), h = static_cast<unsigned short>(icon.height);
        memcpy(icon.image + 0x14, &w, 2);
        memcpy(icon.image + 0x16, &h, 2);
        icon.image[0x1A] = static_cast<unsigned char>(icon.levels.size());
        const char* name = icon.name;
        memcpy(icon.image + 0x20, &name, 8);
        memcpy(icon.material, &name, 8);
        const void* ourImage = icon.image;
        const void* ourTable = icon.table;
        for (int i = 0; i < textures; ++i) {
            icon.table[i * 16 + 6] = 0x02 | 0x10 | 0x20 | 0x40; // smooth, smooth between sizes, no repeat either way
            memcpy(icon.table + i * 16 + 8, &ourImage, 8);
        }
        memcpy(icon.material + 0x68, &ourTable, 8);
        icon.made = true;
        char line[160];
        sprintf_s(line, "[engine-glyphs] %s is drawn by the engine (%dx%d)", icon.asset, icon.width, icon.height);
        LogFromController(line);
    }
    memcpy(icon.image, &icon.texture, 8);
    return icon.material;
}

// ---- the hooks -----------------------------------------------------------------------------------------------------

void* Hook_MaterialLookup(const char* name, int track)
{
    if (name && strncmp(name, "NCPG", 4) == 0 && strlen(name) == kNameLength) {
        const int index = atoi(name + 4);
        IconLock lock;
        if (index >= 0 && index < g_iconCount && !g_icons[index].failed) {
            if (void* material = IconMaterial(g_icons[index])) return material;
        }
        return nullptr; // the renderer leaves the place empty then
    }
    return g_realMaterialLookup(name, track);
}

int Hook_BindText(int client, const char* command, char* out, int outSize, char onlyOne)
{
    if (command && out && reinterpret_cast<uintptr_t>(_ReturnAddress()) != g_controlsPageReturn && EngineGlyphs_ActiveX64()) {
        if (strcmp(command, "skip") == 0) InterlockedExchange(&g_readyUpMs, static_cast<LONG>(GetTickCount()));
        char asset[32] = {};
        if (TryGetGlyphAssetNameForCommandX64(command, asset, sizeof(asset)) && EngineGlyphs_WriteIconX64(asset, out, outSize)) return 1;
    }
    return g_realBindText(client, command, out, outSize, onlyOne);
}

// Which strings have a key typed into them, by name where the key may be translated.
const char* MenuKeyFor(const char* reference)
{
    static const struct { const char* reference; const char* key; } kKeys[] = {
        { "PLATFORM_BACK_SHORTCUT", "ESC" }, { "PLATFORM_BACK_CAPS", "ESC" }, { "PLATFORM_BACK_BUTTON", "ESC" },
        { "PLATFORM_MW3_BACK", "ESC" }, { "PLATFORM_FRIENDS_SHORTCUT", "F" }, { "PLATFORM_GAMESUMMARY_SHORTCUT", "G" },
        { "PLATFORM_LEADERBOARDS_SHORTCUT", "F1" }, { "PLATFORM_FILTER_SHORTCUT", "F1" },
        { "PLATFORM_REFRESH_SHORTCUT", "F1" }, { "PLATFORM_SAVESETTINGS_SHORTCUT", "F1" },
        { "PLATFORM_CHALLENGES_SHORTCUT", "F1" }, { "PLATFORM_DLCSEARCH_TOGGLE_ON", "F1" },
        { "PLATFORM_DLCSEARCH_TOGGLE_OFF", "F1" },
    };
    for (const auto& k : kKeys) {
        if (strcmp(reference, k.reference) == 0) return k.key;
    }
    return nullptr;
}

const char* Hook_Localize(const char* reference)
{
    const char* text = g_realLocalize(reference);
    // Two corner buttons whose words are used elsewhere too: B quits from the main screen, A goes on from the summary.
    const bool quit = reference && strcmp(reference, "MENU_QUIT") == 0;
    const bool goOn = reference && strcmp(reference, "MENU_CONTINUE") == 0;
    const bool corner = quit || goOn;
    if (!reference || !text || (!corner && strncmp(reference, "PLATFORM_", 9) != 0) || !EngineGlyphs_ActiveX64()) return text;
    if (corner && !(quit ? IsMainScreenTopmostX64() : IsSummaryTopmostX64())) return text;

    char asset[32] = {};
    char icon[40] = {};
    // Handed out like the engine's own results: used at once. Sixteen are kept, for callers that ask for a few in a row.
    static thread_local char s_text[16][256];
    static thread_local unsigned s_turn = 0;
    char* out = s_text[s_turn % 16];

    if (strcmp(reference, "PLATFORM_NAVBAR_BUTTON_FOCUSED_SELECTBUTTON") == 0) {
        InterlockedIncrement(&g_selectAsked);
        if (!TryGetMenuGlyphAssetNameForKeyName("ENTER", asset, sizeof(asset)) || !EngineGlyphs_WriteIconX64(asset, icon, sizeof(icon))) return text;
        strcpy_s(out, sizeof(s_text[0]), icon);
        ++s_turn;
        return out;
    }
    if (corner) {
        if (!TryGetMenuGlyphAssetNameForKeyName(quit ? "ESC" : "ENTER", asset, sizeof(asset)) || !EngineGlyphs_WriteIconX64(asset, icon, sizeof(icon))) return text;
        sprintf_s(out, sizeof(s_text[0]), "%s %s", text, icon);
        ++s_turn;
        return out;
    }
    if (strcmp(reference, "PLATFORM_RELOAD") == 0) {
        if (!TryGetPickupGlyphAssetName(asset, sizeof(asset)) || !EngineGlyphs_WriteIconX64(asset, icon, sizeof(icon))) return text;
        if (strcmp(text, "Reload") == 0) sprintf_s(out, sizeof(s_text[0]), "Press %s To Reload", icon);
        else sprintf_s(out, sizeof(s_text[0]), "%s %s", icon, text);
        ++s_turn;
        return out;
    }

    // A key typed into the text: from its colour code to the last return to white ("^2Right Mouse^7/^2F1^7" is one).
    const char* key = MenuKeyFor(reference);
    bool found = false;
    const char* from = nullptr;
    const char* to = nullptr;
    if (key) {
        for (const char* p = text; *p && !from; ++p) {
            if (p[0] == '^' && (p[1] == '2' || p[1] == '3')) from = p;
        }
        for (const char* p = from; p && *p; ++p) {
            if (p[0] == '^' && p[1] == '7') to = p + 2;
        }
        if (from && !to) to = from + strlen(from);
        found = from && TryGetMenuGlyphAssetNameForKeyName(key, asset, sizeof(asset));
    } else {
        // Fire and aim, written out in square brackets on PC.
        const char* command = strcmp(reference, "PLATFORM_VEH_FIRE") == 0 || strcmp(reference, "PLATFORM_PRESS_BUTTON_TO_CONFIRM_TARGET") == 0 ? "+attack"
                            : strcmp(reference, "PLATFORM_USE_BUTTONLOOK_TO_AIM") == 0 ? "+speed_throw" : nullptr;
        if (!command) return text;
        from = strchr(text, '[');
        to = from ? strchr(from, ']') : nullptr;
        if (to) ++to;
        found = to && TryGetGlyphAssetNameForCommandX64(command, asset, sizeof(asset));
    }
    if (!found || !EngineGlyphs_WriteIconX64(asset, icon, sizeof(icon))) return text;
    if (static_cast<size_t>(from - text) + strlen(icon) + strlen(to) >= sizeof(s_text[0])) return text;
    sprintf_s(out, sizeof(s_text[0]), "%.*s%s%s", static_cast<int>(from - text), text, icon, to);
    ++s_turn;
    return out;
}

int Hook_TextWidth(const char* text, int maxChars, void* font, unsigned flags)
{
    if (!text || !font || !EngineGlyphs_HasIconX64(text)) return g_realTextWidth(text, maxChars, font, flags);
    const int pixelHeight = *reinterpret_cast<const int*>(static_cast<const unsigned char*>(font) + 8);
    int widest = 0;
    char line[1024];
    for (const char* p = text; *p;) {
        size_t n = 0;
        int icons = 0;
        while (*p && *p != '\n' && *p != '\r') {
            if (p[0] == '^' && (p[1] == 1 || p[1] == 2) && p[2] && p[3] && p[4]) {
                const int width = (p[2] - 16) * pixelHeight + 16;
                icons += (width + ((width >> 31) & 31)) >> 5; // as the engine rounds it
                for (int skip = 5 + p[4]; skip > 0 && *p; --skip) ++p;
                continue;
            }
            if (n + 1 < sizeof(line)) line[n++] = *p;
            ++p;
        }
        line[n] = '\0';
        const int width = icons + (n ? g_realTextWidth(line, maxChars, font, flags) : 0);
        if (width > widest) widest = width;
        while (*p == '\n' || *p == '\r') ++p;
    }
    return widest;
}

bool Hook(uintptr_t target, void* detour, void** original, const char* what)
{
    void* at = reinterpret_cast<void*>(target);
    if (MH_CreateHook(at, detour, original) == MH_OK) return true;
    char line[160];
    sprintf_s(line, "[engine-glyphs] could not hook %s: the overlay icons stay", what);
    LogFromController(line);
    return false;
}

}  // namespace

bool EngineGlyphs_ActiveX64()
{
    return g_installed && g_modConfig.engineGlyphs && ShouldDrawGlyphOverlay_Exported();
}

bool EngineGlyphs_HasIconX64(const char* text)
{
    for (const char* p = text; p && (p = strchr(p, '^')) != nullptr; ++p) {
        if (p[1] == 1) return true;
    }
    return false;
}

bool EngineGlyphs_WriteIconX64(const char* assetName, char* out, int outSize)
{
    constexpr int kNeeds = 2 + 5 + kNameLength + 1;
    if (!assetName || !assetName[0] || !out || outSize < kNeeds) return false;
    char name[kNameLength + 1];
    float shape;
    {
        IconLock lock;
        const Icon* icon = FindIcon(assetName);
        if (!icon || icon->height <= 0) return false;
        memcpy(name, icon->name, sizeof(name));
        shape = static_cast<float>(icon->width) / static_cast<float>(icon->height);
    }
    // Sizes are in 32nds of the letter height, counted from 16. A little taller than the letters, as on the consoles.
    constexpr float kSize = 1.2f;
    int width = static_cast<int>(16.0f + 32.0f * kSize * shape + 0.5f);
    if (width > 127) width = 127;
    const int height = static_cast<int>(16.0f + 32.0f * kSize + 0.5f);
    char* p = out;
    *p++ = '^'; *p++ = '7'; // the picture takes the colour of the text around it: white keeps its own
    *p++ = '^'; *p++ = 1;
    *p++ = static_cast<char>(width);
    *p++ = static_cast<char>(height);
    *p++ = static_cast<char>(kNameLength);
    memcpy(p, name, sizeof(name));
    return true;
}

void EngineGlyphs_NoteTextX64(const char* text)
{
    if (EngineGlyphs_IsSelectSlotX64(text)) {
        InterlockedIncrement(&g_selectDrawn);
        const DWORD now = GetTickCount();
        InterlockedExchange(&g_selectDrawnMs, static_cast<LONG>(now ? now : 1)); // 0 is "never"
    }
}

void EngineGlyphs_TakeSelectCountsX64(long* asked, long* drawn)
{
    *asked = InterlockedExchange(&g_selectAsked, 0);
    *drawn = InterlockedExchange(&g_selectDrawn, 0);
}

bool EngineGlyphs_SelectDrawnRecentlyX64()
{
    const DWORD at = static_cast<DWORD>(g_selectDrawnMs);
    return at != 0 && GetTickCount() - at < 250;
}

bool EngineGlyphs_ReplacesOverlayX64()
{
    return g_installed && g_modConfig.engineGlyphs;
}

bool EngineGlyphs_IsSelectSlotX64(const char* text)
{
    return strlen(text) == 2 + 5 + kNameLength && text[2] == '^' && text[3] == 1;
}

const char* EngineGlyphs_BackTextX64()
{
    return EngineGlyphs_ActiveX64() ? Hook_Localize("PLATFORM_BACK_SHORTCUT") : nullptr;
}

bool EngineGlyphs_MainScreenHintX64(bool withDefault, char* out, int outSize)
{
    if (!EngineGlyphs_ActiveX64()) return false;
    char asset[32] = {};
    char icon[40] = {};
    const char* select = g_realLocalize("MENU_SELECT");
    if (!select || !TryGetMenuGlyphAssetNameForKeyName("ENTER", asset, sizeof(asset)) || !EngineGlyphs_WriteIconX64(asset, icon, sizeof(icon))) return false;
    sprintf_s(out, static_cast<size_t>(outSize), "%s %s", icon, select);
    if (!withDefault) return true;
    const char* setDefault = g_realLocalize("MENU_SET_DEFAULT");
    if (!setDefault || !TryGetMenuGlyphAssetNameForKeyName("F", asset, sizeof(asset)) || !EngineGlyphs_WriteIconX64(asset, icon, sizeof(icon))) return true;
    const size_t used = strlen(out);
    sprintf_s(out + used, static_cast<size_t>(outSize) - used, "       %s %s", icon, setDefault);
    return true;
}

float EngineGlyphs_TextUnitsX64(const char* text, void* font, float scale)
{
    if (!g_installed || !text || !font) return 0.0f;
    const int pixelHeight = *reinterpret_cast<const int*>(static_cast<const unsigned char*>(font) + 8);
    return pixelHeight > 0 ? static_cast<float>(Hook_TextWidth(text, 0x7FFFFFFF, font, 0)) * scale * 48.0f / static_cast<float>(pixelHeight) : 0.0f;
}

unsigned long EngineGlyphs_ReadyUpAskedMsX64()
{
    return static_cast<unsigned long>(g_readyUpMs);
}

void EngineGlyphs_ReleaseTexturesX64()
{
    IconLock lock;
    for (int i = 0; i < g_iconCount; ++i) {
        Icon& icon = g_icons[i];
        if (!icon.texture) continue;
        memset(icon.image, 0, 8);
        icon.texture->Release();
        icon.texture = nullptr;
        icon.device = nullptr;
    }
}

void EngineGlyphs_InstallX64()
{
    if (g_installed) return;
    const SigScan::Result bind = SigScan::FindPatternInMainModule(
        "48 89 5C 24 18 55 56 57 41 54 41 57 48 8D AC 24 70 FF FF FF 48 81 EC 90 01 00 00");
    const SigScan::Result width = SigScan::FindPatternInMainModule(
        "48 89 6C 24 20 48 89 4C 24 08 56 41 54 41 55 41 56 41 57 48 83 EC 20 33 F6");
    const SigScan::Result icon = SigScan::FindPatternInMainModule(
        "BA 07 00 00 00 C6 44 1D 00 00 48 8D 4D 00 E8 ?? ?? ?? ?? 48 85 C0");
    const SigScan::Result controls = SigScan::FindPatternInMainModule(
        "48 8B 96 50 01 00 00 4C 8D 84 24 B0 00 00 00 41 8B 0E 41 B9 00 01 00 00 C6 44 24 20 00 E8");
    const SigScan::Result localize = SigScan::FindPatternInMainModule(
        "40 53 48 83 EC 20 80 39 15 48 8B D9 75 ?? 48 FF C3 EB ?? E8 ?? ?? ?? ?? 48 85 C0 75 ?? 48 8D 0D ?? ?? ?? ?? 48 2B CB");
    // The controls page's call must go to the very function we found, or something is not what we think it is.
    const bool same = controls.found && bind.found && SigScan::ResolveRipRelative(controls.address + 29, 5) == bind.address;
    if (!bind.found || !width.found || !icon.found || !localize.found || !same) {
        char line[200];
        sprintf_s(line, "[engine-glyphs] not found (bind=%d width=%d icon=%d controls=%d text=%d): the overlay icons stay",
                  bind.found, width.found, icon.found, same, localize.found);
        LogFromController(line);
        return;
    }
    g_controlsPageReturn = controls.address + 34;
    const uintptr_t lookup = SigScan::ResolveRipRelative(icon.address + 14, 5);
    if (!Hook(lookup, reinterpret_cast<void*>(&Hook_MaterialLookup), reinterpret_cast<void**>(&g_realMaterialLookup), "the picture lookup") ||
        !Hook(width.address, reinterpret_cast<void*>(&Hook_TextWidth), reinterpret_cast<void**>(&g_realTextWidth), "the text width") ||
        !Hook(bind.address, reinterpret_cast<void*>(&Hook_BindText), reinterpret_cast<void**>(&g_realBindText), "the key names") ||
        !Hook(localize.address, reinterpret_cast<void*>(&Hook_Localize), reinterpret_cast<void**>(&g_realLocalize), "the texts")) return;
    for (const uintptr_t at : { lookup, width.address, bind.address, localize.address }) {
        if (MH_EnableHook(reinterpret_cast<void*>(at)) != MH_OK) { // they pass everything through until g_installed is set
            LogFromController("[engine-glyphs] could not switch a hook on: the overlay icons stay");
            return;
        }
    }
    g_installed = true;
    LogFromController("[engine-glyphs] ready: button icons are part of the game's own text");
}
