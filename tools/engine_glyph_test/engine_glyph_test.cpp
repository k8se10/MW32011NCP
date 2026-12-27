// Offline test of proxy_d3d9/src/engine_glyphs_x64.cpp against the game's own code. Never starts the game: the exe is
// mapped as a file that is not run, its text functions are hooked and called with a font made here.
//   engine_glyph_test.exe "<path to iw5sp.exe>" <folder with button_glyphs> <picture to write, .bmp>
#define NOMINMAX
#include "../../proxy_d3d9/src/engine_glyphs_x64.cpp"
#include <wincodec.h>
#include <map>
#include <string>
#pragma comment(lib, "d3d9.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "user32.lib")

ModConfig g_modConfig;
static bool g_overlay = true, g_mainScreen = false;
static int g_failed = 0, g_passed = 0;
static HMODULE g_game;
static std::string g_folder;
static IDirect3DDevice9* g_device;

void LogFromController(const char* m) { printf("  log: %s\n", m); }
void* GetLastKnownRenderDevice() { return g_device; }
extern "C" bool ShouldDrawGlyphOverlay_Exported() { return g_overlay; }
static bool g_summary = false;
extern "C" bool IsMainScreenTopmostX64() { return g_mainScreen; }
extern "C" bool IsSummaryTopmostX64() { return g_summary; }
static bool Give(char* out, size_t size, const char* name) { strncpy_s(out, size, name, _TRUNCATE); return true; }
bool TryGetMenuGlyphAssetNameForKeyName(const char* key, char* out, size_t size)
{
    static const std::map<std::string, const char*> k{ { "ESC", "xbox360_b" }, { "F", "xbox360_y" }, { "G", "xbox360_x" }, { "F1", "xbox360_back" }, { "ENTER", "xbox360_a" } };
    const auto i = k.find(key); return i != k.end() && Give(out, size, i->second);
}
bool TryGetPickupGlyphAssetName(char* out, size_t size) { return Give(out, size, "xbox360_x"); }
extern "C" bool TryGetGlyphAssetNameForCommandX64(const char* c, char* out, size_t size)
{
    if (!strcmp(c, "+activate")) return Give(out, size, "xbox360_x");
    if (!strcmp(c, "+attack")) return Give(out, size, "xbox360_rt");
    if (!strcmp(c, "skip")) return Give(out, size, "xbox360_y");
    return false;
}
extern "C" bool DecodeGlyphIconPixelsX64(const char* name, DWORD** out, UINT* w, UINT* h)
{
    const std::string file = g_folder + "\\" + name + ".png"; const std::wstring wide(file.begin(), file.end());
    IWICImagingFactory* f = nullptr; IWICBitmapDecoder* d = nullptr; IWICBitmapFrameDecode* b = nullptr; IWICFormatConverter* c = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) || FAILED(f->CreateDecoderFromFilename(wide.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &d))) return false;
    d->GetFrame(0, &b); f->CreateFormatConverter(&c); c->Initialize(b, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);
    c->GetSize(w, h); *out = new DWORD[static_cast<size_t>(*w) * *h]; c->CopyPixels(nullptr, *w * 4, *w * *h * 4, reinterpret_cast<BYTE*>(*out)); return true;
}

// The mod's scanner looks in the running program; here it has to look in the mapped game.
namespace SigScan {
Result FindPatternInMainModule(const char* pattern, int)
{
    std::vector<int> want; for (const char* p = pattern; *p;) { while (*p == ' ') ++p; if (!*p) break; if (*p == '?') { want.push_back(-1); while (*p == '?') ++p; } else { want.push_back(static_cast<int>(strtol(p, nullptr, 16))); p += 2; } }
    const auto base = reinterpret_cast<unsigned char*>(g_game); const auto nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const IMAGE_SECTION_HEADER* s = IMAGE_FIRST_SECTION(nt); Result r; int found = 0;
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++s) { if (!(s->Characteristics & IMAGE_SCN_MEM_EXECUTE) || memcmp(s->Name, ".text", 6)) continue;
        const unsigned char* a = base + s->VirtualAddress; for (size_t k = 0; k + want.size() <= s->Misc.VirtualSize; ++k) { size_t m = 0; while (m < want.size() && (want[m] < 0 || a[k + m] == want[m])) ++m; if (m == want.size() && ++found == 1) r.address = reinterpret_cast<uintptr_t>(a + k); } }
    r.found = found == 1; return r;
}
}

static void Check(bool ok, const char* what) { ok ? ++g_passed : ++g_failed; printf("%s  %s\n", ok ? "ok  " : "FAIL", what); }

static const std::map<std::string, const char*> kTexts{
    { "PLATFORM_BACK_SHORTCUT", "Back ^2ESC^7" }, { "PLATFORM_FRIENDS_SHORTCUT", "Freunde ^2F^7" }, { "PLATFORM_LEADERBOARDS_SHORTCUT", "Leaderboards ^2Right Mouse^7/^2F1^7" },
    { "PLATFORM_NAVBAR_BUTTON_FOCUSED_SELECTBUTTON", " " }, { "PLATFORM_RELOAD", "Reload" }, { "PLATFORM_MANTLE", "Press^3 &&1 ^7to  " }, { "PLATFORM_VEH_FIRE", "[Left Mouse] Fire" },
    { "MENU_QUIT", "Quit" }, { "MENU_CONTINUE", "Continue" }, { "MENU_SELECT", "Select" }, { "MENU_SET_DEFAULT", "Set as Default" }, { "KEY_UNBOUND", "Unbound" } };
static const char* FakeLocalize(const char* r) { const auto i = kTexts.find(r); return i == kTexts.end() ? r : i->second; }
static alignas(16) unsigned char g_white[0x80], g_whiteTable[16], g_whiteImage[0x28];
static void* FakeLookup(const char* name, int) { static const char* own = "ui_cursor"; if (strcmp(name, own)) return nullptr; const void* t = g_whiteTable; const void* i = g_whiteImage; memcpy(g_white, &own, 8); g_white[0x56] = 1; memcpy(g_white + 0x68, &t, 8); memcpy(g_whiteTable + 8, &i, 8); return g_white; }

int main(int argc, char** argv)
{
    if (argc < 4) return 2;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED); g_folder = argv[2];
    g_game = LoadLibraryExA(argv[1], nullptr, DONT_RESOLVE_DLL_REFERENCES); if (!g_game) { printf("cannot map the game: %lu\n", GetLastError()); return 2; }
    MH_Initialize(); EngineGlyphs_InstallX64(); Check(g_installed, "every place found and hooked"); if (!g_installed) return 1;
    const uintptr_t base = reinterpret_cast<uintptr_t>(g_game);
    Check(g_controlsPageReturn == base + 0x2a7d02, "the controls page's call is the one that keeps key names");

    // A font of the game's own shape: letters i wide by their code
    struct Glyph { unsigned short letter; signed char x, y; unsigned char dx, w, h, pad; float uv[4]; }; static_assert(sizeof(Glyph) == 0x18);
    static Glyph glyphs[96]; for (int i = 0; i < 96; ++i) { glyphs[i].letter = static_cast<unsigned short>(32 + i); glyphs[i].dx = static_cast<unsigned char>(5 + i % 7); }
    struct Font { const char* name; int pixelHeight, count; void *material, *glow; Glyph* glyphs; } font{ "test", 27, 96, nullptr, nullptr, glyphs };
    const auto width = reinterpret_cast<TextWidthFn>(base + 0x1b80f0);
    const auto wrap = reinterpret_cast<const char* (*)(const char*, int, int, void*, float)>(base + 0x1b7ce0);

    char out[256] = {}; const auto bind = reinterpret_cast<BindTextFn>(base + 0x2a3680);
    Check(bind(0, "+activate", out, sizeof(out), 0) == 1 && EngineGlyphs_HasIconX64(out) && strlen(out) == 15, "a prompt's key becomes an icon");
    char tiny[10] = {}; Check(!EngineGlyphs_WriteIconX64("xbox360_x", tiny, sizeof(tiny)) && !tiny[0], "too little room: nothing written");
    Check(!EngineGlyphs_WriteIconX64("no_such_picture", out, sizeof(out)), "no such picture: nothing written");
    g_realLocalize = &FakeLocalize; g_realMaterialLookup = &FakeLookup;
    const auto text = [&](const char* r) { return std::string(Hook_Localize(r)); }; const auto icon = [&](const char* a) { char b[40] = {}; EngineGlyphs_WriteIconX64(a, b, sizeof(b)); return std::string(b); };
    Check(text("PLATFORM_BACK_SHORTCUT") == "Back " + icon("xbox360_b"), "Back");
    Check(text("PLATFORM_FRIENDS_SHORTCUT") == "Freunde " + icon("xbox360_y"), "Friends, in another language");
    Check(text("PLATFORM_LEADERBOARDS_SHORTCUT") == "Leaderboards " + icon("xbox360_back"), "Leaderboards: both keys make one icon");
    Check(text("PLATFORM_NAVBAR_BUTTON_FOCUSED_SELECTBUTTON") == icon("xbox360_a"), "the select slot");
    Check(text("PLATFORM_RELOAD") == "Press " + icon("xbox360_x") + " To Reload", "Reload");
    Check(text("PLATFORM_VEH_FIRE") == icon("xbox360_rt") + " Fire", "Fire in a vehicle");
    Check(text("PLATFORM_MANTLE") == "Press^3 &&1 ^7to  ", "a text the game fills in itself is left alone");
    Check(text("MENU_QUIT") == "Quit", "Quit elsewhere stays"); g_mainScreen = true; Check(text("MENU_QUIT") == "Quit " + icon("xbox360_b"), "Quit on the main screen"); g_mainScreen = false;
    Check(text("MENU_CONTINUE") == "Continue", "Continue elsewhere stays"); g_summary = true; Check(text("MENU_CONTINUE") == "Continue " + icon("xbox360_a"), "Continue on the summary"); g_summary = false;
    g_overlay = false; Check(text("PLATFORM_BACK_SHORTCUT") == "Back ^2ESC^7", "mouse and keyboard in use: untouched"); g_overlay = true;
    g_modConfig.engineGlyphs = false; Check(text("PLATFORM_BACK_SHORTCUT") == "Back ^2ESC^7", "switched off: untouched"); g_modConfig.engineGlyphs = true;

    // Widths: the game's own line breaker says where a text stops fitting. Ours has to agree to the dot.
    const auto engines = [&](const std::string& s) { int lo = 0, hi = 4000; while (lo < hi) { const int mid = (lo + hi) / 2; const char* e = wrap(s.c_str(), 0x7fffffff, mid, &font, 1.0f); if (*e == '\0') hi = mid; else lo = mid + 1; } return lo; };
    for (const std::string& s : { std::string("Hold a bit"), "Press " + icon("xbox360_x") + " to pick up", "Back " + icon("xbox360_b"), icon("xbox360_lb") + " and " + icon("xbox360_rt") + " x" }) { const int ours = width(s.c_str(), 0x7fffffff, &font, 0), theirs = engines(s); char w[96]; sprintf_s(w, "width of a text: ours %d, the line breaker's %d", ours, theirs); Check(ours == theirs, w); }
    const std::string two = "Teammate ready\nPress " + icon("xbox360_y") + " to ready up"; Check(width(two.c_str(), 0x7fffffff, &font, 0) == std::max(width("Teammate ready", 0x7fffffff, &font, 0), width(two.c_str() + 15, 0x7fffffff, &font, 0)), "two lines: the wider one counts");

    char line[160] = {}; Check(EngineGlyphs_MainScreenHintX64(false, line, sizeof(line)) && std::string(line) == icon("xbox360_a") + " Select", "main screen, Multiplayer: Select alone");
    Check(EngineGlyphs_MainScreenHintX64(true, line, sizeof(line)) && std::string(line) == icon("xbox360_a") + " Select       " + icon("xbox360_y") + " Set as Default", "main screen: Select and Set as Default");
    Check(EngineGlyphs_TextUnitsX64(line, &font, 0.375f) > 0, "it has a width to be centred by");
    EngineGlyphs_NoteTextX64(line); Check(!EngineGlyphs_SelectDrawnRecentlyX64(), "a line with icons is not the select slot"); EngineGlyphs_NoteTextX64(icon("xbox360_a").c_str()); Check(EngineGlyphs_SelectDrawnRecentlyX64(), "the select slot is noticed");

    // The materials, with a real device
    HWND window = CreateWindowA("STATIC", "", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, nullptr, nullptr); IDirect3D9* d3d = Direct3DCreate9(D3D_SDK_VERSION); D3DPRESENT_PARAMETERS pp{}; pp.Windowed = TRUE; pp.SwapEffect = D3DSWAPEFFECT_DISCARD; pp.hDeviceWindow = window;
    if (d3d && SUCCEEDED(d3d->CreateDevice(0, D3DDEVTYPE_HAL, window, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &g_device))) {
        const std::string e = icon("xbox360_a"); const std::string name = e.substr(7);
        auto* m = static_cast<unsigned char*>(Hook_MaterialLookup(name.c_str(), 7)); Check(m && m != g_white, "the lookup gives our own material"); if (m) {
            const auto* table = *reinterpret_cast<unsigned char**>(m + 0x68); const auto* image = *reinterpret_cast<unsigned char* const*>(table + 8); auto* t = *reinterpret_cast<IDirect3DTexture9* const*>(image); Check(t && t->GetLevelCount() == image[0x1A] && t->GetLevelCount() > 3, "with our texture and its smaller sizes"); Check(!strcmp(*reinterpret_cast<const char**>(m), name.c_str()), "under its own name");
            Check(g_whiteTable[6] == 0 && *reinterpret_cast<void**>(g_whiteTable + 8) == g_whiteImage, "the game's material is unchanged"); EngineGlyphs_ReleaseTexturesX64(); Check(!*reinterpret_cast<void* const*>(image), "given back before the device goes"); Hook_MaterialLookup(name.c_str(), 7); Check(*reinterpret_cast<void* const*>(image) != nullptr, "and made again"); }
        Check(Hook_MaterialLookup("NCPG9999", 7) == nullptr, "an unknown icon draws nothing"); EngineGlyphs_ReleaseTexturesX64();
        Check(g_device->Release() == 0, "nothing of ours keeps the device alive");
    } else printf("  no graphics device here: materials not tested\n");

    // Every icon at the sizes it is drawn at, on dark and light, to look at
    const char* all[] = { "xbox360_a", "xbox360_b", "xbox360_x", "xbox360_y", "xbox360_lb", "xbox360_rb", "xbox360_lt", "xbox360_rt", "xbox360_back", "xbox360_start", "xboxmodern_ls", "xboxmodern_rs", "ps_cross", "ps_triangle", "ps_l1", "ps_r2", "dpad_up", "stick_ls_up" }; const int W = 1440, H = 340; std::vector<DWORD> pic(W * H); for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) pic[static_cast<size_t>(y) * W + x] = y < H / 2 ? 0x20241F : 0x99A199;
    for (int band = 0; band < 2; ++band) { int x0 = 10; for (const char* a : all) { IconLock lock; Icon* i = FindIcon(a); if (!i) { printf("  missing %s\n", a); continue; } int y0 = band * H / 2 + 8; for (size_t l = 0; l < i->levels.size(); ++l) { const int w = std::max(1, i->width >> l), h = std::max(1, i->height >> l); if (h > 80 || h < 12) continue; for (int y = 0; y < h && y0 + y < H; ++y) for (int x = 0; x < w && x0 + x < W; ++x) { const DWORD s = i->levels[l][static_cast<size_t>(y) * w + x]; DWORD& d = pic[static_cast<size_t>(y0 + y) * W + x0 + x]; const unsigned al = s >> 24; DWORD r = 0; for (int c = 0; c < 24; c += 8) r |= (((s >> c & 255) * al + (d >> c & 255) * (255 - al)) / 255) << c; d = r; } y0 += h + 6; } x0 += 78; } }
    BITMAPFILEHEADER fh{ 0x4D42, static_cast<DWORD>(54 + pic.size() * 4), 0, 0, 54 }; BITMAPINFOHEADER ih{ 40, W, -H, 1, 32, BI_RGB }; FILE* f = nullptr; if (!fopen_s(&f, argv[3], "wb") && f) { fwrite(&fh, 14, 1, f); fwrite(&ih, 40, 1, f); fwrite(pic.data(), 4, pic.size(), f); fclose(f); }
    printf("%d passed, %d failed\n", g_passed, g_failed); return g_failed ? 1 : 0;
}
