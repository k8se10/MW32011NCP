// MW32011NCP Configurator (2026-12-09): a small native settings window for mw3ncp_config.ini.
//
// Stands in for the in-game options screen that was never finished. It reads the real INI the mod
// uses, builds one row per key, and takes each row's label, help text and widget type from the file
// itself (the comment lines above a key become its help; "0 = Low, 1 = High" style lists become a
// drop-down; 0/1 keys become check boxes). Nothing is hardcoded per key, so a new key the mod adds
// shows up here without a change to this tool. Saves go through WritePrivateProfileString, which
// edits only the changed lines and keeps every comment, the same API the mod reads with. The mod
// reloads the file within about a second while the game runs, so "Apply instantly" gives live tuning.
//
// Plain Win32 + common controls: one exe, no runtime to install. x64, built by configurator/ncp_configurator.vcxproj.
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <dxgi.h> // real GPU list for [Video] PreferredGpuName -- EnumAdapters, no D3D device needed
#include <shellapi.h>
#include <uxtheme.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

// GDI+ headers want min/max, which NOMINMAX removed.
using std::min;
using std::max;
#include <objidl.h> // IUnknown for GDI+ (WIN32_LEAN_AND_MEAN leaves it out)
#include <gdiplus.h>

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace {

enum class Kind { Check, Combo, Edit };

struct Row
{
    std::string section, key, orig, cur, help, group;
    Kind kind = Kind::Edit;
    std::vector<std::pair<std::string, std::string>> opts; // value, label (Combo)
    bool restart = false;
    // Read from the comment text (see Enrich): what the setting needs, its default and range, and short tags.
    std::string defVal;
    bool hasDef = false;
    double rmin = 0, rmax = 0;
    bool hasRange = false;
    std::vector<std::pair<std::string, std::string>> reqKeys; // "Needs X=Y" in the help: key, value
    std::vector<std::pair<int, std::string>> reqs;            // the same, resolved to a row index
    std::vector<std::string> tags;
    HWND ctl = nullptr;
    bool Dirty() const { return cur != orig; }
};

std::vector<Row> g_rows;
std::string g_iniPath;
std::string g_gameDir;
HWND g_main, g_nav, g_search, g_page, g_btnSave, g_btnRevert, g_btnFolder, g_btnLog, g_chkDev, g_chkLive, g_btnTestConfig;
HFONT g_font, g_fontBold, g_fontKey, g_fontSmall;
int g_dpi = 96;
int g_contentH = 0;
std::vector<std::string> g_sections;

int S(int v) { return MulDiv(v, g_dpi, 96); }

enum : int
{
    ID_NAV = 1, ID_SEARCH, ID_SAVE, ID_REVERT, ID_FOLDER, ID_LOG, ID_DEV, ID_LIVE, ID_SAVE_TEST,
    ID_CTL_BASE = 1000, ID_HELP_BASE = 6000,
    ID_PRESET_COMBO = 9000, ID_PRESET_APPLY = 9001
};

// ---- INI parsing -----------------------------------------------------------------------------------

std::string Trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

std::string Lower(std::string s)
{
    for (char& c : s) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return s;
}

bool IsInt(const std::string& s, long& out)
{
    if (s.empty()) return false;
    size_t i = (s[0] == '-') ? 1 : 0;
    if (i >= s.size()) return false;
    for (size_t k = i; k < s.size(); ++k)
        if (!isdigit(static_cast<unsigned char>(s[k]))) return false;
    out = atol(s.c_str());
    return true;
}

// "0 = Low, 1 = Medium" -> (0,Low),(1,Medium). A number only counts when it stands alone ("1.0 = x" and
// ">= 0.0" are not list entries).
void ParseOptionList(const std::string& h, std::vector<std::pair<std::string, std::string>>& out)
{
    for (size_t i = 0; i < h.size(); ++i) {
        if (h[i] != '=' || (i + 1 < h.size() && h[i + 1] == '=')) continue;
        size_t j = i;
        while (j > 0 && h[j - 1] == ' ') --j;
        const size_t end = j;
        while (j > 0 && isdigit(static_cast<unsigned char>(h[j - 1]))) --j;
        if (j == end) continue;
        if (j > 0 && std::string(" ,(:;").find(h[j - 1]) == std::string::npos) continue;
        const std::string num = h.substr(j, end - j);
        size_t k = i + 1;
        while (k < h.size() && h[k] == ' ') ++k;
        int depth = 0;
        size_t e = k;
        for (; e < h.size(); ++e) {
            const char c = h[e];
            if (c == '(') ++depth;
            else if (c == ')' && depth > 0) --depth;
            else if (depth == 0 && (c == ',' || c == ';')) break;
            else if (depth == 0 && c == '.' && (e + 1 >= h.size() || h[e + 1] == ' ')) break;
            else if (depth == 0 && c == ' ') { // "0=off 1=on": the next entry starts at " <digits> ="
                size_t q = e + 1;
                while (q < h.size() && isdigit(static_cast<unsigned char>(h[q]))) ++q;
                if (q > e + 1) { while (q < h.size() && h[q] == ' ') ++q; if (q < h.size() && h[q] == '=') break; }
            }
        }
        std::string label = Trim(h.substr(k, e - k));
        if (label.empty()) continue;
        if (label.size() > 44) label = label.substr(0, 41) + "...";
        bool dup = false;
        for (auto& o : out) if (o.first == num) dup = true;
        if (!dup) out.push_back({ num, label });
    }
}

bool HasNumericRange(const std::string& h)
{
    for (size_t i = 1; i + 1 < h.size(); ++i)
        if (h[i] == '-' && isdigit(static_cast<unsigned char>(h[i - 1])) && isdigit(static_cast<unsigned char>(h[i + 1]))) return true;
    return false;
}

// Word lists in the help ("One of: Default, Tactical or Lefty.") for text-valued keys. Only used when the
// current value is itself one of the words, so a free-text key is never turned into a fixed list.
bool ParseWordList(const std::string& help, const std::string& cur, std::vector<std::pair<std::string, std::string>>& out)
{
    if (cur.empty()) return false;
    std::vector<std::string> sentences;
    size_t a = 0;
    for (size_t i = 0; i <= help.size(); ++i) {
        const bool end = i == help.size() || (help[i] == '.' && (i + 1 >= help.size() || help[i + 1] == ' '));
        if (end) { sentences.push_back(help.substr(a, i - a)); a = i + 1; }
    }
    for (std::string sent : sentences) {
        const size_t colon = sent.rfind(':');
        if (colon != std::string::npos) sent = sent.substr(colon + 1);
        const size_t paren = sent.find(" (");
        if (paren != std::string::npos) sent = sent.substr(0, paren);
        std::string t;
        for (size_t i = 0; i < sent.size(); ++i) {
            if (sent.compare(i, 4, " or ") == 0) { t += ','; i += 3; } else t += sent[i];
        }
        std::vector<std::string> words;
        size_t st = 0;
        bool ok = true;
        for (size_t i = 0; i <= t.size(); ++i) {
            if (i == t.size() || t[i] == ',') {
                std::string w = Trim(t.substr(st, i - st));
                st = i + 1;
                if (w.empty()) continue;
                bool word = isalpha(static_cast<unsigned char>(w[0])) != 0;
                for (char c : w) if (!isalnum(static_cast<unsigned char>(c)) && c != '_') word = false;
                if (!word) { ok = false; break; }
                words.push_back(w);
            }
        }
        if (!ok || words.size() < 2) continue;
        bool has = false;
        for (auto& w : words) if (Lower(w) == Lower(cur)) has = true;
        if (!has) continue;
        out.clear();
        for (auto& w : words) out.push_back({ w, w });
        return true;
    }
    return false;
}

// A standalone number of 2 or more in the help ("up to 2", "default 3") means the key is not a plain switch.
bool HasNumberAtLeastTwo(const std::string& h)
{
    for (size_t i = 0; i < h.size();) {
        if (!isdigit(static_cast<unsigned char>(h[i]))) { ++i; continue; }
        size_t j = i;
        while (j < h.size() && isdigit(static_cast<unsigned char>(h[j]))) ++j;
        const bool glued = (i > 0 && (isalpha(static_cast<unsigned char>(h[i - 1])) || h[i - 1] == '.')) ||
                           (j < h.size() && (isalpha(static_cast<unsigned char>(h[j])) || h[j] == '.'));
        if (!glued && atol(h.substr(i, j - i).c_str()) >= 2) return true;
        i = j;
    }
    return false;
}

// Names that mean a quantity, so a current value of 0 or 1 is not a switch.
bool NameLooksNumeric(const std::string& key)
{
    static const char* hints[] = { "intensity", "strength", "scale", "percent", "count", "ms", "radius", "distance", "threshold",
                                   "step", "res", "pixel", "sensitivity", "magnitude", "degrees", "index", "threads", "value" };
    const std::string k = Lower(key);
    for (const char* h : hints) {
        const std::string hs = h;
        const size_t at = k.find(hs);
        if (at == std::string::npos) continue;
        if ((hs == "ms" || hs == "res") && k.size() != at + hs.size()) continue; // suffix only (FireDurationMs, not Resource)
        return true;
    }
    return false;
}

// Real GPUs on this machine, via DXGI (no D3D9 device needed, so this works even
// with the game not running). One entry per real adapter description, in
// EnumAdapters' own order (DXVK and the mod's own LegacyD3D9 adapter search both
// enumerate the same way, so this list matches what PreferredGpuName actually
// searches against). A Microsoft Basic Render Driver software adapter is skipped
// -- never a real choice for "which GPU draws the game".
std::vector<std::string> DetectGpuNames()
{
    std::vector<std::string> names;
    IDXGIFactory* factory = nullptr;
    if (FAILED(CreateDXGIFactory(__uuidof(IDXGIFactory), reinterpret_cast<void**>(&factory))) || !factory) return names;
    for (UINT i = 0;; ++i) {
        IDXGIAdapter* adapter = nullptr;
        if (factory->EnumAdapters(i, &adapter) != S_OK) break;
        DXGI_ADAPTER_DESC desc{};
        if (SUCCEEDED(adapter->GetDesc(&desc)) && wcscmp(desc.Description, L"Microsoft Basic Render Driver") != 0) {
            char buf[128] = {};
            WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, buf, sizeof(buf), nullptr, nullptr);
            if (buf[0]) names.push_back(buf);
        }
        adapter->Release();
    }
    factory->Release();
    return names;
}

void Classify(Row& r)
{
    if (Lower(r.key) == "preferredgpuname") {
        r.opts.clear();
        r.opts.push_back({ "", "Default (OS/driver choice)" });
        for (const auto& name : DetectGpuNames()) r.opts.push_back({ name, name });
        // This combo is CBS_DROPDOWNLIST (pick-only, not editable) -- if the saved value
        // doesn't match anything detected here (the ini was copied from a different
        // machine, or someone hand-edited it), add it as its own entry so it stays
        // visible and selected instead of silently falling out of the list.
        bool matches = false;
        for (const auto& o : r.opts) if (o.first == r.cur) matches = true;
        if (!matches && !r.cur.empty()) r.opts.push_back({ r.cur, "not detected on this machine" });
        r.kind = Kind::Combo;
        return;
    }
    long v = 0;
    const bool isInt = IsInt(r.cur, v);
    r.restart = Lower(r.help).find("restart") != std::string::npos;
    ParseOptionList(r.help, r.opts);
    if (isInt) {
        bool found = false;
        for (auto& o : r.opts) if (atol(o.first.c_str()) == v) found = true;
        bool has0 = false, has1 = false;
        for (auto& o : r.opts) { if (o.first == "0") has0 = true; if (o.first == "1") has1 = true; }
        if ((v == 0 || v == 1) && r.opts.size() <= 2 && !NameLooksNumeric(r.key) && !HasNumericRange(r.help) &&
            ((has0 && has1) || !HasNumberAtLeastTwo(r.help))) {
            r.kind = Kind::Check;
            r.opts.clear();
            return;
        }
        if (found && r.opts.size() >= 3) {
            std::sort(r.opts.begin(), r.opts.end(),
                [](const auto& a, const auto& b) { return atol(a.first.c_str()) < atol(b.first.c_str()); });
            r.kind = Kind::Combo;
            return;
        }
    }
    r.opts.clear();
    if (!isInt && ParseWordList(r.help, r.cur, r.opts)) { r.kind = Kind::Combo; return; }
    r.opts.clear();
    r.kind = Kind::Edit;
}

bool LoadIni(const std::string& path)
{
    HANDLE f = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    const DWORD size = GetFileSize(f, nullptr);
    std::string data(size, '\0');
    DWORD got = 0;
    ReadFile(f, data.data(), size, &got, nullptr);
    CloseHandle(f);
    data.resize(got);

    g_rows.clear();
    g_sections.clear();
    std::string section, group;
    std::vector<std::string> comments;
    size_t pos = 0;
    while (pos <= data.size()) {
        size_t nl = data.find('\n', pos);
        if (nl == std::string::npos) nl = data.size();
        std::string line = Trim(data.substr(pos, nl - pos));
        pos = nl + 1;
        if (line.empty()) { comments.clear(); continue; }
        if (line[0] == ';') {
            std::string t = Trim(line.substr(1));
            if (t.rfind("----", 0) == 0) {
                size_t a = t.find_first_not_of("- "), b = t.find_last_not_of("- ");
                group = a == std::string::npos ? "" : t.substr(a, b - a + 1);
                comments.clear();
            } else {
                comments.push_back(t);
            }
            continue;
        }
        if (line[0] == '[') {
            size_t e = line.find(']');
            section = line.substr(1, e == std::string::npos ? std::string::npos : e - 1);
            comments.clear();
            group.clear();
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos || section.empty()) continue;
        Row r;
        r.section = section;
        r.key = Trim(line.substr(0, eq));
        r.orig = r.cur = Trim(line.substr(eq + 1));
        for (const std::string& c : comments) { if (!r.help.empty()) r.help += ' '; r.help += c; }
        r.group = group;
        comments.clear();
        if (section == "Meta") continue; // internal schema marker, not a setting
        Classify(r);
        if (std::find(g_sections.begin(), g_sections.end(), section) == g_sections.end()) g_sections.push_back(section);
        g_rows.push_back(std::move(r));
    }
    return true;
}

// ---- Finding the INI ----------------------------------------------------------------------------------

bool FileExists(const std::string& p) { return GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

std::string ExeDir()
{
    char buf[MAX_PATH];
    GetModuleFileNameA(nullptr, buf, MAX_PATH);
    std::string s = buf;
    return s.substr(0, s.find_last_of("\\/"));
}

std::string FindIni(const char* argPath)
{
    if (argPath && *argPath && FileExists(argPath)) return argPath;
    std::string p = ExeDir() + "\\mw3ncp_config.ini";
    if (FileExists(p)) return p;
    char steam[MAX_PATH] = {};
    DWORD sz = sizeof(steam);
    if (RegGetValueA(HKEY_CURRENT_USER, "Software\\Valve\\Steam", "SteamPath", RRF_RT_REG_SZ, nullptr, steam, &sz) == ERROR_SUCCESS) {
        std::string s = steam;
        for (char& c : s) if (c == '/') c = '\\';
        p = s + "\\steamapps\\common\\Call of Duty Modern Warfare 3\\mw3ncp_config.ini";
        if (FileExists(p)) return p;
    }
    return "";
}

std::string BrowseForIni()
{
    char file[MAX_PATH] = "mw3ncp_config.ini";
    OPENFILENAMEA ofn = { sizeof(ofn) };
    ofn.lpstrFilter = "mw3ncp_config.ini\0mw3ncp_config.ini\0All files\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = "Find mw3ncp_config.ini (in the Call of Duty Modern Warfare 3 folder)";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    return GetOpenFileNameA(&ofn) ? file : "";
}

// ---- Look: Windows 7 Aero (see-through glass frame, flat white panels, soft blue accents) ------------
// The frame (header, thin side and bottom borders) is real DWM glass: it is painted with per-pixel
// alpha and left clear, so the backdrop shows through. Everything inside is an opaque panel. Shapes
// are GDI+, text is GDI; every non-interactive piece of the page is painted by the page itself.

namespace G = Gdiplus;

G::Color A(int a, int r, int g, int b) { return G::Color(static_cast<BYTE>(a), static_cast<BYTE>(r), static_cast<BYTE>(g), static_cast<BYTE>(b)); }
COLORREF Rgb(int r, int g, int b) { return RGB(r, g, b); }

const COLORREF kBarRgb = RGB(240, 243, 249); // toolbar and bottom command bar

std::wstring W(const std::string& s)
{
    if (s.empty()) return L"";
    const int n = MultiByteToWideChar(CP_ACP, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_ACP, 0, s.c_str(), static_cast<int>(s.size()), &w[0], n);
    return w;
}

void RoundPath(G::GraphicsPath& p, float x, float y, float w, float h, float r)
{
    r = std::max(1.0f, std::min(r, std::min(w, h) / 2.0f));
    const float d = r * 2;
    p.AddArc(x, y, d, d, 180, 90);
    p.AddArc(x + w - d, y, d, d, 270, 90);
    p.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    p.AddArc(x, y + h - d, d, d, 90, 90);
    p.CloseFigure();
}

// A Windows 7 style box: a two-tone vertical fill (hard split at the middle, like Aero buttons), a
// 1px outline and a faint white inner highlight. c0/c1 are the upper half, c2/c3 the lower half.
void FlatBox(G::Graphics& g, float x, float y, float w, float h, float r, G::Color c0, G::Color c1, G::Color c2, G::Color c3, G::Color rim, bool inner = true)
{
    if (w < 3 || h < 3) return;
    G::GraphicsPath p;
    RoundPath(p, x + 0.5f, y + 0.5f, w - 1, h - 1, r);
    G::LinearGradientBrush br(G::PointF(x, y), G::PointF(x, y + h + 0.01f), c0, c3);
    G::Color cols[4] = { c0, c1, c2, c3 };
    G::REAL pos[4] = { 0.0f, 0.499f, 0.5f, 1.0f };
    br.SetInterpolationColors(cols, pos, 4);
    g.FillPath(&br, &p);
    if (inner) {
        G::GraphicsPath ip;
        RoundPath(ip, x + 1.5f, y + 1.5f, w - 3, h - 3, std::max(1.0f, r - 1));
        G::Pen hp(A(140, 255, 255, 255), 1.0f);
        g.DrawPath(&hp, &ip);
    }
    G::Pen pen(rim, 1.0f);
    g.DrawPath(&pen, &p);
}

// Single-tone convenience form.
void FlatBox(G::Graphics& g, float x, float y, float w, float h, float r, G::Color top, G::Color bot, G::Color rim, bool inner = true)
{
    FlatBox(g, x, y, w, h, r, top, top, bot, bot, rim, inner);
}

// Small flat blue disc, used only for the window icon.
void Orb(G::Graphics& g, float x, float y, float s)
{
    G::GraphicsPath p;
    p.AddEllipse(x, y, s, s);
    G::LinearGradientBrush br(G::PointF(x, y), G::PointF(x, y + s), A(255, 120, 190, 244), A(255, 30, 100, 190));
    g.FillPath(&br, &p);
    G::Pen rim(A(230, 255, 255, 255), std::max(1.0f, s / 16.0f));
    g.DrawEllipse(&rim, x + s * 0.06f, y + s * 0.06f, s * 0.88f, s * 0.88f);
}

struct MemDC
{
    HDC dc = nullptr;
    HBITMAP bmp = nullptr, old = nullptr;
    int w = 0, h = 0;
    MemDC(HDC target, int width, int height) : w(std::max(1, width)), h(std::max(1, height))
    {
        dc = CreateCompatibleDC(target);
        bmp = CreateCompatibleBitmap(target, w, h);
        old = static_cast<HBITMAP>(SelectObject(dc, bmp));
    }
    ~MemDC()
    {
        SelectObject(dc, old);
        DeleteObject(bmp);
        DeleteDC(dc);
    }
};

// ---- Text helpers -----------------------------------------------------------------------------------

void DrawTxt(HDC dc, HFONT f, COLORREF c, const std::string& s, RECT rc, UINT fmt)
{
    HFONT o = static_cast<HFONT>(SelectObject(dc, f));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, c);
    DrawTextA(dc, s.c_str(), -1, &rc, fmt | DT_NOPREFIX);
    SelectObject(dc, o);
}

int TextW(HFONT f, const std::string& s)
{
    HDC dc = GetDC(nullptr);
    HFONT o = static_cast<HFONT>(SelectObject(dc, f));
    SIZE sz = {};
    GetTextExtentPoint32A(dc, s.c_str(), static_cast<int>(s.size()), &sz);
    SelectObject(dc, o);
    ReleaseDC(nullptr, dc);
    return sz.cx;
}

int FontH(HFONT f)
{
    HDC dc = GetDC(nullptr);
    HFONT o = static_cast<HFONT>(SelectObject(dc, f));
    TEXTMETRICA tm = {};
    GetTextMetricsA(dc, &tm);
    SelectObject(dc, o);
    ReleaseDC(nullptr, dc);
    return tm.tmHeight;
}

// ---- Setting metadata (parsed from the comment text) -----------------------------------------------

bool EqNoCase(const std::string& a, const std::string& b) { return Lower(a) == Lower(b); }

bool ToNumber(const std::string& s, double& out)
{
    if (s.empty()) return false;
    char* e = nullptr;
    out = strtod(s.c_str(), &e);
    return e && *e == 0;
}

std::string FmtNum(double v)
{
    char b[48];
    if (std::fabs(v - std::round(v)) < 1e-9) sprintf_s(b, "%.0f", v);
    else sprintf_s(b, "%g", v);
    return b;
}

bool ValuesEqual(const std::string& a, const std::string& b)
{
    double x, y;
    if (ToNumber(a, x) && ToNumber(b, y)) return std::fabs(x - y) < 1e-9;
    return EqNoCase(a, b);
}

std::string StripDefaultTag(std::string s)
{
    const std::string l = Lower(s);
    const size_t p = l.find("(default)");
    if (p != std::string::npos) s = Trim(s.substr(0, p) + s.substr(p + 9));
    return s;
}

// What a stored value means to a person: "on", "3 = Max Quality", or the plain text.
std::string Display(const Row& r, const std::string& v)
{
    if (r.kind == Kind::Check) return v == "1" ? "on" : v == "0" ? "off" : v;
    if (r.kind == Kind::Combo)
        for (const auto& o : r.opts)
            if (EqNoCase(o.first, v)) {
                const std::string lab = StripDefaultTag(o.second);
                return (lab.empty() || EqNoCase(lab, o.first)) ? o.first : o.first + " = " + lab;
            }
    return v.empty() ? "(empty)" : v;
}

bool TokenChar(char c) { return isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-' || c == '_'; }

void FindDefault(Row& r)
{
    const std::string& h = r.help;
    const std::string lh = Lower(h);
    // "1 = on (default), 0 = off" and "3 = Max Quality (default)"
    std::vector<std::pair<std::string, std::string>> o;
    ParseOptionList(h, o);
    for (const auto& e : o)
        if (Lower(e.second).find("(default)") != std::string::npos) { r.defVal = e.first; r.hasDef = true; return; }
    for (const auto& e : r.opts)
        if (Lower(e.second).find("(default)") != std::string::npos) { r.defVal = e.first; r.hasDef = true; return; }
    // "Vulkan (default), LegacyD3D9": the word before the marker names an option
    for (size_t p = lh.find("(default)"); p != std::string::npos; p = lh.find("(default)", p + 1)) {
        size_t e = p;
        while (e > 0 && h[e - 1] == ' ') --e;
        size_t b = e;
        while (b > 0 && TokenChar(h[b - 1])) --b;
        const std::string tok = h.substr(b, e - b);
        for (const auto& op : r.opts)
            if (EqNoCase(op.first, tok)) { r.defVal = op.first; r.hasDef = true; return; }
        if (r.kind == Kind::Check && (tok == "on" || tok == "off")) { r.defVal = tok == "on" ? "1" : "0"; r.hasDef = true; return; }
    }
    // "(default 30)", "Default 145"
    for (size_t p = lh.find("default"); p != std::string::npos; p = lh.find("default", p + 1)) {
        size_t q = p + 7;
        while (q < h.size() && h[q] == ' ') ++q;
        size_t e = q;
        while (e < h.size() && TokenChar(h[e])) ++e;
        std::string tok = h.substr(q, e - q);
        while (!tok.empty() && (tok.back() == '.' || tok.back() == '-')) tok.pop_back();
        double d;
        if (!tok.empty() && ToNumber(tok, d)) { r.defVal = tok; r.hasDef = true; return; }
    }
}

void FindRange(Row& r)
{
    double orig;
    if (r.kind != Kind::Edit || !ToNumber(r.orig, orig)) return;
    const std::string& h = r.help;
    for (size_t i = 0; i < h.size(); ++i) {
        if (!isdigit(static_cast<unsigned char>(h[i]))) continue;
        if (i > 0 && (isalnum(static_cast<unsigned char>(h[i - 1])) || h[i - 1] == '.')) continue;
        char* e1 = nullptr;
        const double a = strtod(h.c_str() + i, &e1);
        if (!e1 || *e1 != '-' || !isdigit(static_cast<unsigned char>(e1[1]))) { i = static_cast<size_t>(e1 - h.c_str()); continue; }
        char* e2 = nullptr;
        const double b = strtod(e1 + 1, &e2);
        if (b > a && orig >= a - 1e-9 && orig <= b + 1e-9) { r.rmin = a; r.rmax = b; r.hasRange = true; return; }
        i = static_cast<size_t>((e2 ? e2 : e1) - h.c_str());
    }
}

void FindNeeds(Row& r)
{
    const std::string lh = Lower(r.help);
    for (const char* kw : { "needs ", "requires " }) {
        for (size_t p = lh.find(kw); p != std::string::npos; p = lh.find(kw, p + 1)) {
            size_t q = p + strlen(kw);
            size_t e = q;
            while (e < r.help.size() && (isalnum(static_cast<unsigned char>(r.help[e])) || r.help[e] == '_')) ++e;
            const std::string key = r.help.substr(q, e - q);
            size_t k = e;
            while (k < r.help.size() && r.help[k] == ' ') ++k;
            if (key.empty() || k >= r.help.size() || r.help[k] != '=') continue;
            ++k;
            while (k < r.help.size() && r.help[k] == ' ') ++k;
            size_t v = k;
            while (v < r.help.size() && TokenChar(r.help[v])) ++v;
            std::string val = r.help.substr(k, v - k);
            while (!val.empty() && (val.back() == '.' || val.back() == '-')) val.pop_back();
            if (!val.empty()) r.reqKeys.push_back({ key, val });
        }
    }
}

// Runs once after the file is loaded.
void Enrich()
{
    for (size_t i = 0; i < g_rows.size(); ++i) {
        Row& r = g_rows[i];
        FindDefault(r);
        FindRange(r);
        FindNeeds(r);
        const std::string lh = Lower(r.help);
        if (lh.find("campaign/survival only") != std::string::npos || lh.find("survival only") != std::string::npos)
            r.tags.push_back("Campaign/Survival only");
        // Stage tag from the comment's own leading marker ("BETA: ...", "PREVIEW: ...", "EXPERIMENTAL ...").
        {
            size_t p = 0;
            while (p < r.help.size() && (r.help[p] == ' ' || r.help[p] == ';')) ++p;
            const std::string head = Lower(r.help.substr(p, 14));
            if (head.rfind("beta", 0) == 0) r.tags.push_back("Beta");
            else if (head.rfind("preview", 0) == 0) r.tags.push_back("Preview");
            else if (head.rfind("experimental", 0) == 0) r.tags.push_back("Experimental");
        }
        if (lh.find("rtx") != std::string::npos) r.tags.push_back("RTX GPU");
        if (r.restart) r.tags.push_back("Restart");
    }
    for (size_t i = 0; i < g_rows.size(); ++i) {
        Row& r = g_rows[i];
        for (const auto& rk : r.reqKeys)
            for (size_t j = 0; j < g_rows.size(); ++j)
                if (j != i && EqNoCase(g_rows[j].key, rk.first)) { r.reqs.push_back({ static_cast<int>(j), rk.second }); break; }
    }
}

bool Invalid(const Row& r) // a number setting whose text is not a number
{
    double d;
    if (r.kind != Kind::Edit || !ToNumber(r.orig, d)) return false;
    return !ToNumber(r.cur, d);
}

bool OutOfRange(const Row& r)
{
    double d;
    if (r.kind != Kind::Edit || !r.hasRange || !ToNumber(r.cur, d)) return false;
    return d < r.rmin - 1e-9 || d > r.rmax + 1e-9;
}

// ---- Page (scrolling list of rows) -----------------------------------------------------------------

std::string ReadControl(const Row& r)
{
    if (!r.ctl) return r.cur;
    switch (r.kind) {
    case Kind::Check: return SendMessageA(r.ctl, BM_GETCHECK, 0, 0) == BST_CHECKED ? "1" : "0";
    case Kind::Combo: {
        const int i = static_cast<int>(SendMessageA(r.ctl, CB_GETCURSEL, 0, 0));
        return (i >= 0 && i < static_cast<int>(r.opts.size())) ? r.opts[static_cast<size_t>(i)].first : r.cur;
    }
    default: {
        char buf[256] = {};
        GetWindowTextA(r.ctl, buf, sizeof(buf));
        return Trim(buf);
    }
    }
}

void SyncFromControls()
{
    for (Row& r : g_rows) if (r.ctl) r.cur = ReadControl(r);
}

int DirtyCount()
{
    int n = 0;
    for (const Row& r : g_rows) if (r.Dirty()) ++n;
    return n;
}

// ---- Visual Enhancements page and presets ----------------------------------------------------------------
// A dedicated page that gathers the visual-enhancement settings of [Video] (the groups below) in one place
// and offers presets. It is a view over the same rows: nothing is stored twice, and a preset only edits row
// values, which then save like any other change.
const char* const kVesName = "Visual Enhancements";

bool InSuite(const Row& r)
{
    if (r.section != "Video") return false;
    static const char* const kGroups[] = { "Graphics API", "Resolution, sharpening", "Texture quality", "Motion blur",
                                           "Image quality", "Curved surfaces", "Ray tracing" };
    for (const char* g : kGroups) if (r.group.rfind(g, 0) == 0) return true;
    return false;
}

constexpr int kPresetCount = 5;
const char* const kPresetName[kPresetCount] = { "Off (original look)", "Light", "Balanced", "High", "Ultra" };
const char* const kPresetInfo[kPresetCount] = {
    "Turns the whole suite off: the game's original picture. Does not touch the graphics API or DLSS.",
    "Sharpening and 16x anisotropic filtering only. Almost no performance cost.",
    "125% render scale, sharpening, motion blur, better lighting and 2x AI textures. A good default for most GPUs.",
    "150% render scale, 4x AI textures, high-quality shadows and lighting. Needs a strong GPU.",
    "200% render scale plus curved surfaces (preview). Needs a very strong GPU; how far this stays smooth depends on the map and mode."
};
struct PresetVal { const char* key; const char* v[kPresetCount]; };
// Ray tracing and the dust pass (beta) are never switched on by a preset. The graphics API,
// DLSS and the shadow-activation tweaks are left alone because they depend on the player's hardware.
const PresetVal kPresetVals[] = {
    { "InternalRenderScalePercent", { "100",  "100",  "125",  "150",  "200"  } },
    { "FsrSharpenEnabled",          { "0",    "1",    "1",    "1",    "1"    } },
    { "FsrSharpenStrength",         { "0.30", "0.30", "0.50", "0.70", "0.70" } },
    { "SmaaEnabled",                { "0",    "0",    "0",    "0",    "0"    } },
    { "TextureRenderRes",           { "1x",   "1x",   "2x",   "4x",   "4x"   } },
    { "MotionBlurEnabled",          { "0",    "0",    "1",    "1",    "1"    } },
    { "MotionBlurStrength",         { "0.60", "0.60", "0.60", "0.60", "0.60" } },
    { "ForceAnisotropicFiltering",  { "0",    "1",    "1",    "1",    "1"    } },
    { "ForceHighQualityShadows",    { "0",    "0",    "0",    "1",    "1"    } },
    { "ForceHighQualityLighting",   { "0",    "0",    "1",    "1",    "1"    } },
    { "CurvedSurfaces",             { "0",    "0",    "0",    "0",    "1"    } },
    { "RayTracing",                 { "0",    "0",    "0",    "0",    "0"    } },
    { "ModernizeSandstormFx",       { "0",    "0",    "0",    "0",    "0"    } },
};

int FindVideoRow(const char* key)
{
    for (size_t i = 0; i < g_rows.size(); ++i)
        if (g_rows[i].section == "Video" && g_rows[i].key == key) return static_cast<int>(i);
    return -1;
}

bool SameValue(const std::string& a, const std::string& b)
{
    if (EqNoCase(a, b)) return true;
    char *ea = nullptr, *eb = nullptr;
    const double x = strtod(a.c_str(), &ea), y = strtod(b.c_str(), &eb);
    return !a.empty() && !b.empty() && *ea == '\0' && *eb == '\0' && std::fabs(x - y) < 1e-6;
}

// The preset whose values the rows currently match (every key the file has), or -1 for a custom mix.
int MatchPreset()
{
    for (int p = 0; p < kPresetCount; ++p) {
        bool all = true;
        for (const PresetVal& pv : kPresetVals) {
            const int i = FindVideoRow(pv.key);
            if (i >= 0 && !SameValue(g_rows[static_cast<size_t>(i)].cur, pv.v[p])) { all = false; break; }
        }
        if (all) return p;
    }
    return -1;
}

int g_presetSel = 2; // the preset shown in the drop-down (Balanced until the player picks another)

bool SectionDirty(const std::string& s)
{
    for (const Row& r : g_rows) {
        if (!r.Dirty()) continue;
        if (s == kVesName ? InSuite(r) : r.section == s) return true;
    }
    return false;
}

// Layout state (main-window client coordinates) and look.
std::string g_statusText;
RECT g_statusRc, g_searchRc, g_navRc, g_pageRc;
RECT g_centerRc, g_toolRc, g_barRc;
int g_hdrH = 0, g_navHot = -1;
HBRUSH g_brPanel, g_brWhite, g_brBad, g_brWarn;
HICON g_icon;
HFONT g_fontLink;

void SetStatus(const std::string& s)
{
    g_statusText = s;
    InvalidateRect(g_main, &g_statusRc, FALSE);
}

void UpdateTitle()
{
    const int d = DirtyCount();
    std::string t = "MW32011NCP Configurator";
    if (d) t += "  -  " + std::to_string(d) + " unsaved change" + (d == 1 ? "" : "s");
    SetWindowTextA(g_main, t.c_str());
    EnableWindow(g_btnSave, d > 0);
    EnableWindow(g_btnRevert, d > 0);
    RECT hdr = { 0, 0, 100000, g_hdrH };
    InvalidateRect(g_main, &hdr, FALSE);
    InvalidateRect(g_nav, nullptr, FALSE);
    InvalidateRect(g_page, nullptr, FALSE);
}

HWND Make(const char* cls, const char* text, DWORD style, int x, int y, int w, int h, int id, DWORD ex = 0)
{
    HWND c = CreateWindowExA(ex, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, g_page, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        GetModuleHandleA(nullptr), nullptr);
    SendMessageA(c, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    return c;
}

int MeasureText(HFONT f, const std::string& text, int width)
{
    HDC dc = GetDC(g_page);
    HFONT old = static_cast<HFONT>(SelectObject(dc, f));
    RECT rc = { 0, 0, width, 0 };
    DrawTextA(dc, text.c_str(), -1, &rc, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, old);
    ReleaseDC(g_page, dc);
    return rc.bottom + 2;
}

std::string SelectedSection()
{
    const int i = static_cast<int>(SendMessageA(g_nav, LB_GETCURSEL, 0, 0));
    if (i < 0) return "";
    char buf[128] = {};
    SendMessageA(g_nav, LB_GETTEXT, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(buf));
    return buf;
}

void ResetScroll()
{
    RECT rc;
    GetClientRect(g_page, &rc);
    SCROLLINFO si = { sizeof(si), SIF_RANGE | SIF_PAGE | SIF_POS };
    si.nMin = 0;
    si.nMax = std::max(g_contentH, 1) - 1;
    si.nPage = static_cast<UINT>(rc.bottom);
    si.nPos = 0;
    SetScrollInfo(g_page, SB_VERT, &si, TRUE);
}

// What the page paints (content coordinates; the page subtracts the scroll position).
struct Item
{
    int type = 1; // 0 group heading, 1 setting card, 2 message
    RECT card = {}, label = {}, help = {}, ctl = {};
    int row = -1;
    int tagsW = 0;
    std::string text;
    std::string text2; // type 3 (preset bar): the status and description lines
};
std::vector<Item> g_items;

// The small lines under a card's help: requirements, default, range. Computed from live values so
// they follow edits, with a fixed count per row so the layout never shifts.
struct LineDraw
{
    int kind = 0;       // 0 info, 1 requirement met, 2 requirement not met / warning
    std::string text;   // drawn after the icon (kinds 1-2) or at the left (kind 0)
    std::string link;   // clickable text after it ("Set it", "Reset to default")
    int linkRow = -1;
    std::string linkVal;
    RECT rc = {}, linkRc = {};
};

int LineCountFor(const Row& r) { return static_cast<int>(r.reqs.size()) + ((r.hasDef || r.hasRange) ? 1 : 0); }

constexpr int kLineH = 18;

void BuildLines(const Row& r, const RECT& help, std::vector<LineDraw>& out)
{
    out.clear();
    int y = help.bottom + S(2);
    const int x = help.left, w = help.right - help.left;
    for (const auto& rq : r.reqs) {
        const Row& t = g_rows[static_cast<size_t>(rq.first)];
        LineDraw L;
        const bool ok = ValuesEqual(t.cur, rq.second);
        L.kind = ok ? 1 : 2;
        L.text = "Needs " + t.key + " = " + Display(t, rq.second);
        if (!ok) {
            L.text += "   (now " + Display(t, t.cur) + ", so this has no effect yet)";
            L.link = "Set it";
            L.linkRow = rq.first;
            L.linkVal = rq.second;
        }
        L.rc = { x, y, x + w, y + S(kLineH) };
        out.push_back(L);
        y += S(kLineH);
    }
    if (r.hasDef || r.hasRange) {
        LineDraw L;
        L.kind = 0;
        if (r.hasDef) L.text = "Default: " + Display(r, r.defVal);
        if (r.hasRange) L.text += std::string(L.text.empty() ? "" : "   \xB7   ") + "Range: " + FmtNum(r.rmin) + " to " + FmtNum(r.rmax);
        if (OutOfRange(r)) { L.kind = 2; L.text += "   (outside the range: the mod uses the nearest allowed value)"; }
        if (r.hasDef && !ValuesEqual(r.cur, r.defVal)) {
            L.link = "Reset to default";
            L.linkRow = static_cast<int>(&r - &g_rows[0]);
            L.linkVal = r.defVal;
        }
        L.rc = { x, y, x + w, y + S(kLineH) };
        out.push_back(L);
    }
    for (LineDraw& L : out) {
        if (L.link.empty()) continue;
        const int tx = L.rc.left + (L.kind == 0 ? 0 : S(20)) + TextW(g_fontSmall, L.text) + S(12);
        L.linkRc = { tx, L.rc.top, tx + TextW(g_fontSmall, L.link) + 2, L.rc.bottom };
    }
}

// A closed drop-down must not react to the mouse wheel: scrolling the page with the pointer over a
// combo box would otherwise change its value without the user meaning to. The wheel scrolls the page
// instead; only an open list scrolls itself.
LRESULT CALLBACK ComboSub(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR)
{
    if (m == WM_MOUSEWHEEL && !SendMessageA(h, CB_GETDROPPEDSTATE, 0, 0)) {
        SendMessageA(g_page, WM_MOUSEWHEEL, w, l);
        return 0;
    }
    if (m == WM_NCDESTROY) RemoveWindowSubclass(h, ComboSub, 2);
    return DefSubclassProc(h, m, w, l);
}

void BuildPage()
{
    SyncFromControls();
    for (Row& r : g_rows) r.ctl = nullptr;
    for (HWND c = GetWindow(g_page, GW_CHILD); c;) { HWND n = GetWindow(c, GW_HWNDNEXT); DestroyWindow(c); c = n; }
    g_items.clear();

    char filterBuf[128] = {};
    GetWindowTextA(g_search, filterBuf, sizeof(filterBuf));
    const std::string filter = Lower(Trim(filterBuf));
    const std::string section = SelectedSection();
    const bool showDev = SendMessageA(g_chkDev, BM_GETCHECK, 0, 0) == BST_CHECKED;

    RECT rc;
    GetClientRect(g_page, &rc);
    const int pageW = rc.right - GetSystemMetrics(SM_CXVSCROLL);
    const int pad = S(14), ip = S(14), cardW = pageW - 2 * pad;
    const int labelW = std::max(S(190), std::min(S(300), cardW * 36 / 100));
    const int editH = FontH(g_font);
    int y = S(12);
    std::string lastGroup = "\x01";
    int shown = 0;

    if (filter.empty() && section == kVesName) {   // preset bar
        Item b;
        b.type = 3;
        const int match = MatchPreset();
        b.text = "Preset";
        const std::string now = match >= 0 ? std::string("These settings currently match: ") + kPresetName[match]
                                           : std::string("These settings are a custom mix (no preset matches).");
        const std::string info = std::string(kPresetInfo[g_presetSel]) + " Presets only change the settings on this page, never ray tracing or the beta dust pass.";
        const std::string note = now + "\n" + info;
        const int top = y + S(12), innerL = pad + ip, innerW = cardW - 2 * ip, rowH = S(28);
        b.label = { innerL, top, innerL + S(80), top + rowH };
        const int comboX = innerL + S(88), comboW = S(220);
        HWND combo = Make("COMBOBOX", "", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, comboX, top + S(1), comboW, S(220), ID_PRESET_COMBO);
        SetWindowTheme(combo, L"CFD", nullptr);
        SetWindowSubclass(combo, ComboSub, 2, 0);
        for (int k = 0; k < kPresetCount; ++k) SendMessageA(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(kPresetName[k]));
        SendMessageA(combo, CB_SETCURSEL, static_cast<WPARAM>(g_presetSel), 0);
        Make("BUTTON", "Apply preset", BS_PUSHBUTTON | WS_TABSTOP, comboX + comboW + S(10), top, S(130), rowH, ID_PRESET_APPLY);
        const int hh = MeasureText(g_font, note, innerW);
        b.help = { innerL, top + rowH + S(6), innerL + innerW, top + rowH + S(6) + hh };
        b.text2 = note;
        b.card = { pad, y, pad + cardW, b.help.bottom + S(12) };
        g_items.push_back(b);
        y = b.card.bottom + S(10);
    }

    for (size_t i = 0; i < g_rows.size(); ++i) {
        Row& r = g_rows[i];
        if (r.section == "Developer" && !showDev) continue;
        if (filter.empty()) {
            if (section == kVesName ? !InSuite(r) : r.section != section) continue;
        } else if (Lower(r.key).find(filter) == std::string::npos && Lower(r.help).find(filter) == std::string::npos &&
                   Lower(r.section).find(filter) == std::string::npos) {
            continue;
        }
        ++shown;
        if (filter.empty() && r.group != lastGroup && !r.group.empty()) {
            Item g;
            g.type = 0;
            g.text = r.group;
            const int tw = TextW(g_fontBold, r.group) + S(30);
            g.card = { pad, y + S(4), pad + tw, y + S(4) + S(28) };
            g_items.push_back(g);
            y += S(42);
        }
        lastGroup = r.group;

        Item it;
        it.type = 1;
        it.row = static_cast<int>(i);
        int tagsW = 0;
        for (const std::string& t : r.tags) tagsW += TextW(g_fontSmall, t) + S(20) + S(6);
        it.tagsW = tagsW;
        const int id = ID_CTL_BASE + static_cast<int>(i);
        const int top = y + S(12);
        const int innerL = pad + ip, innerW = cardW - 2 * ip;
        const int rowH = S(28);
        int helpL = innerL;
        std::string label = r.key;
        if (!filter.empty()) label = r.section + " / " + r.key;
        if (r.kind == Kind::Check) {
            const int bw = innerW - (tagsW ? tagsW + S(8) : 0);
            r.ctl = Make("BUTTON", label.c_str(), BS_AUTOCHECKBOX | WS_TABSTOP, innerL, top, std::max(S(120), bw), rowH, id);
            SendMessageA(r.ctl, BM_SETCHECK, r.cur == "1" ? BST_CHECKED : BST_UNCHECKED, 0);
            helpL = innerL + S(30);
        } else {
            it.text = label;
            it.label = { innerL, top, innerL + labelW, top + rowH };
            const int ctlX = innerL + labelW + S(8);
            const int ctlW = std::max(S(120), std::min(S(300), innerW - labelW - S(8) - (tagsW ? tagsW + S(8) : 0)));
            it.ctl = { ctlX, top, ctlX + ctlW, top + rowH };
            if (r.kind == Kind::Combo) {
                r.ctl = Make("COMBOBOX", "", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, ctlX, top + S(1), ctlW, S(220), id);
                SetWindowTheme(r.ctl, L"CFD", nullptr);
                SetWindowSubclass(r.ctl, ComboSub, 2, 0);
                int sel = -1;
                for (size_t k = 0; k < r.opts.size(); ++k) {
                    const std::string lab = r.opts[k].second;
                    const std::string t = (lab.empty() || EqNoCase(StripDefaultTag(lab), r.opts[k].first)) ? r.opts[k].first + (lab == StripDefaultTag(lab) ? "" : " (default)")
                                                                                                            : r.opts[k].first + " = " + lab;
                    SendMessageA(r.ctl, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(t.c_str()));
                    if (r.opts[k].first == r.cur) sel = static_cast<int>(k);
                }
                SendMessageA(r.ctl, CB_SETCURSEL, static_cast<WPARAM>(sel), 0);
            } else {
                r.ctl = Make("EDIT", r.cur.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, ctlX + S(10), top + (rowH - editH) / 2, ctlW - S(20), editH, id);
            }
        }
        int bottom = top + rowH;
        if (!r.help.empty()) {
            const int hh = MeasureText(g_font, r.help, innerW - (helpL - innerL));
            it.help = { helpL, bottom + S(2), innerL + innerW, bottom + S(2) + hh };
            bottom = it.help.bottom;
        } else {
            it.help = { helpL, bottom, innerL + innerW, bottom };
        }
        bottom += LineCountFor(r) * S(kLineH) + (LineCountFor(r) ? S(2) : 0);
        it.card = { pad, y, pad + cardW, bottom + S(12) };
        g_items.push_back(it);
        y = it.card.bottom + S(10);
    }
    if (shown == 0) {
        Item m;
        m.type = 2;
        m.text = filter.empty() ? "Nothing in this section." : "No settings match your search.";
        m.card = { pad, S(16), pad + cardW, S(60) };
        g_items.push_back(m);
        y = S(70);
    }
    g_contentH = y + S(8);
    ResetScroll();
    InvalidateRect(g_page, nullptr, TRUE);
    UpdateTitle();
}

void RebuildNav()
{
    const std::string keep = SelectedSection();
    SendMessageA(g_nav, LB_RESETCONTENT, 0, 0);
    const bool showDev = SendMessageA(g_chkDev, BM_GETCHECK, 0, 0) == BST_CHECKED;
    int sel = 0, idx = 0;
    for (const std::string& s : g_sections) {
        if (s == "Developer" && !showDev) continue;
        if (s == "Video") {
            SendMessageA(g_nav, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(kVesName));
            if (keep == kVesName) sel = idx;
            ++idx;
        }
        SendMessageA(g_nav, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s.c_str()));
        if (s == keep) sel = idx;
        ++idx;
    }
    SendMessageA(g_nav, LB_SETCURSEL, static_cast<WPARAM>(sel), 0);
}

void ScrollTo(int pos)
{
    SCROLLINFO si = { sizeof(si), SIF_ALL };
    GetScrollInfo(g_page, SB_VERT, &si);
    const int maxPos = std::max(0, si.nMax - static_cast<int>(si.nPage) + 1);
    pos = std::max(0, std::min(pos, maxPos));
    const int delta = si.nPos - pos;
    if (!delta) return;
    si.fMask = SIF_POS;
    si.nPos = pos;
    SetScrollInfo(g_page, SB_VERT, &si, TRUE);
    ScrollWindowEx(g_page, 0, delta, nullptr, nullptr, nullptr, nullptr, SW_SCROLLCHILDREN | SW_INVALIDATE);
    UpdateWindow(g_page);
}

int CurrentScroll()
{
    SCROLLINFO si = { sizeof(si), SIF_POS };
    GetScrollInfo(g_page, SB_VERT, &si);
    return si.nPos;
}

// ---- Painting ------------------------------------------------------------------------------------------

void SmoothAA(G::Graphics& g) { g.SetSmoothingMode(G::SmoothingModeAntiAlias); }

void DrawTagPill(G::Graphics& g, HDC dc, float x, float y, const std::string& text)
{
    G::Color top = A(255, 255, 246, 220), bot = A(255, 255, 234, 188), rim = A(255, 224, 172, 78);
    COLORREF ink = RGB(138, 78, 0);
    if (text == "Campaign/Survival only") { top = A(255, 232, 244, 253); bot = A(255, 206, 230, 248); rim = A(255, 118, 174, 214); ink = RGB(18, 78, 130); }
    else if (text == "RTX GPU") { top = A(255, 238, 248, 228); bot = A(255, 212, 238, 192); rim = A(255, 128, 184, 90); ink = RGB(36, 98, 18); }
    const int w = TextW(g_fontSmall, text) + S(16);
    FlatBox(g, x, y, static_cast<float>(w), static_cast<float>(S(20)), static_cast<float>(S(3)), top, bot, rim);
    g.Flush(G::FlushIntentionSync);
    RECT tr = { static_cast<int>(x), static_cast<int>(y), static_cast<int>(x) + w, static_cast<int>(y) + S(20) };
    DrawTxt(dc, g_fontSmall, ink, text, tr, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
}

void DrawStatusIcon(G::Graphics& g, int kind, float x, float y, float s)
{
    if (kind == 1) { // green round tick
        G::GraphicsPath p;
        p.AddEllipse(x, y, s, s);
        G::LinearGradientBrush br(G::PointF(x, y), G::PointF(x, y + s), A(255, 120, 208, 96), A(255, 48, 150, 38));
        g.FillPath(&br, &p);
        G::Pen rim(A(255, 36, 116, 28), 1.0f);
        g.DrawEllipse(&rim, x, y, s, s);
        G::Pen pen(A(255, 255, 255, 255), std::max(1.5f, s / 6.0f));
        pen.SetStartCap(G::LineCapRound);
        pen.SetEndCap(G::LineCapRound);
        pen.SetLineJoin(G::LineJoinRound);
        G::PointF pts[3] = { G::PointF(x + s * 0.26f, y + s * 0.54f), G::PointF(x + s * 0.44f, y + s * 0.72f), G::PointF(x + s * 0.76f, y + s * 0.30f) };
        g.DrawLines(&pen, pts, 3);
    } else { // amber warning triangle
        G::PointF tri[3] = { G::PointF(x + s / 2, y), G::PointF(x + s, y + s * 0.92f), G::PointF(x, y + s * 0.92f) };
        G::LinearGradientBrush br(G::PointF(x, y), G::PointF(x, y + s), A(255, 255, 214, 100), A(255, 240, 140, 20));
        g.FillPolygon(&br, tri, 3);
        G::Pen rim(A(255, 190, 100, 10), 1.2f);
        rim.SetLineJoin(G::LineJoinRound);
        g.DrawPolygon(&rim, tri, 3);
        G::SolidBrush ink(A(255, 120, 60, 0));
        g.FillRectangle(&ink, x + s * 0.46f, y + s * 0.30f, s * 0.08f, s * 0.34f);
        g.FillEllipse(&ink, x + s * 0.44f, y + s * 0.70f, s * 0.12f, s * 0.12f);
    }
}

void PaintPage(HDC dc, const RECT& clip)
{
    RECT cr;
    GetClientRect(g_page, &cr);
    MemDC m(dc, cr.right, cr.bottom);
    G::Graphics g(m.dc);
    SmoothAA(g);
    g.SetTextRenderingHint(G::TextRenderingHintClearTypeGridFit);
    G::SolidBrush bg(A(255, 243, 246, 251));
    g.FillRectangle(&bg, 0, 0, cr.right, cr.bottom);
    g.Flush(G::FlushIntentionSync);

    const int sc = CurrentScroll();
    for (const Item& it : g_items) {
        RECT card = it.card;
        OffsetRect(&card, 0, -sc);
        if (card.bottom + S(6) < clip.top || card.top - S(6) > clip.bottom) continue;
        const float x = static_cast<float>(card.left), y = static_cast<float>(card.top);
        const float w = static_cast<float>(card.right - card.left), h = static_cast<float>(card.bottom - card.top);

        if (it.type == 0) {
            G::LinearGradientBrush fade(G::PointF(x + w, y + h / 2), G::PointF(x + w + S(900), y + h / 2), A(255, 190, 204, 222), A(0, 190, 204, 222));
            G::Pen fadePen(&fade, 1.0f);
            g.DrawLine(&fadePen, x + w + S(6), y + h / 2, x + w + S(900), y + h / 2);
            g.Flush(G::FlushIntentionSync);
            DrawTxt(m.dc, g_fontBold, RGB(22, 62, 120), it.text, card, DT_SINGLELINE | DT_VCENTER | DT_LEFT);
            continue;
        }
        if (it.type == 2) {
            g.Flush(G::FlushIntentionSync);
            DrawTxt(m.dc, g_font, RGB(92, 115, 136), it.text, card, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
            continue;
        }

        if (it.type == 3) {
            G::GraphicsPath cp;
            RoundPath(cp, x + 0.5f, y + 0.5f, w - 1, h - 1, static_cast<float>(S(3)));
            G::SolidBrush cb(A(255, 255, 255, 255));
            g.FillPath(&cb, &cp);
            G::Pen rim(A(255, 125, 162, 206), 1.0f);
            g.DrawPath(&rim, &cp);
            g.Flush(G::FlushIntentionSync);
            RECT lr = it.label, hr = it.help;
            OffsetRect(&lr, 0, -sc);
            OffsetRect(&hr, 0, -sc);
            DrawTxt(m.dc, g_fontBold, RGB(22, 62, 120), it.text, lr, DT_SINGLELINE | DT_VCENTER | DT_LEFT);
            DrawTxt(m.dc, g_font, RGB(60, 80, 104), it.text2, hr, DT_WORDBREAK | DT_NOPREFIX);
            continue;
        }

        const Row& r = g_rows[static_cast<size_t>(it.row)];
        const bool dirty = r.Dirty();
        {   // flat white card, thin outline, amber accent when changed
            G::GraphicsPath cp;
            RoundPath(cp, x + 0.5f, y + 0.5f, w - 1, h - 1, static_cast<float>(S(3)));
            G::SolidBrush cb(A(255, 255, 255, 255));
            g.FillPath(&cb, &cp);
            G::Pen rim(dirty ? A(255, 236, 168, 80) : A(255, 207, 215, 228), 1.0f);
            g.DrawPath(&rim, &cp);
            if (dirty) {
                G::SolidBrush ab(A(255, 244, 160, 40));
                g.FillRectangle(&ab, x + 1, y + 1, 3.0f, h - 2);
            }
        }
        if (r.kind != Kind::Check) {
            RECT lb = it.label;
            OffsetRect(&lb, 0, -sc);
            g.Flush(G::FlushIntentionSync);
            DrawTxt(m.dc, g_fontKey, RGB(31, 59, 87), it.text, lb, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
            if (r.kind == Kind::Edit) {
                RECT cb = it.ctl;
                OffsetRect(&cb, 0, -sc);
                const bool bad = Invalid(r), warn = OutOfRange(r);
                G::GraphicsPath fp;
                RoundPath(fp, static_cast<float>(cb.left), static_cast<float>(cb.top), static_cast<float>(cb.right - cb.left),
                    static_cast<float>(cb.bottom - cb.top), static_cast<float>(S(3)));
                G::SolidBrush fb(bad ? A(255, 255, 232, 232) : warn ? A(255, 255, 246, 220) : A(255, 255, 255, 255));
                g.FillPath(&fb, &fp);
                G::Pen rim(bad ? A(255, 214, 80, 80) : warn ? A(255, 232, 160, 40) : A(255, 171, 173, 179), 1.0f);
                g.DrawPath(&rim, &fp);
            }
        }
        g.Flush(G::FlushIntentionSync);
        if (!r.help.empty()) {
            RECT hr = it.help;
            OffsetRect(&hr, 0, -sc);
            DrawTxt(m.dc, g_font, RGB(78, 106, 130), r.help, hr, DT_WORDBREAK);
        }
        // requirements, default, range
        std::vector<LineDraw> lines;
        BuildLines(r, it.help, lines);
        for (const LineDraw& L : lines) {
            RECT lr = L.rc;
            OffsetRect(&lr, 0, -sc);
            int tx = lr.left;
            if (L.kind != 0) {
                DrawStatusIcon(g, L.kind, static_cast<float>(lr.left), static_cast<float>(lr.top + (lr.bottom - lr.top - S(14)) / 2), static_cast<float>(S(14)));
                g.Flush(G::FlushIntentionSync);
                tx += S(20);
            }
            RECT tr = { tx, lr.top, lr.right, lr.bottom };
            const COLORREF col = L.kind == 1 ? RGB(40, 125, 50) : L.kind == 2 ? RGB(160, 92, 0) : RGB(92, 115, 136);
            DrawTxt(m.dc, g_fontSmall, col, L.text, tr, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
            if (!L.link.empty()) {
                RECT kr = L.linkRc;
                OffsetRect(&kr, 0, -sc);
                DrawTxt(m.dc, g_fontLink, RGB(18, 100, 180), L.link, kr, DT_SINGLELINE | DT_VCENTER);
            }
        }
        // tags, right-aligned on the first row of the card
        if (!r.tags.empty()) {
            float tx = x + w - S(14);
            const float ty = y + S(12) + (S(28) - S(20)) / 2.0f;
            for (size_t k = r.tags.size(); k-- > 0;) {
                const int tw = TextW(g_fontSmall, r.tags[k]) + S(20);
                tx -= static_cast<float>(tw);
                DrawTagPill(g, m.dc, tx, ty, r.tags[k]);
                tx -= S(6);
            }
        }
    }
    g.Flush(G::FlushIntentionSync);
    BitBlt(dc, clip.left, clip.top, clip.right - clip.left, clip.bottom - clip.top, m.dc, clip.left, clip.top, SRCCOPY);
}

void PaintMain(HDC dc)
{
    RECT cr;
    GetClientRect(g_main, &cr);
    const int W = cr.right, H = cr.bottom;
    if (W < 2 || H < 2) return;

    // 32-bit premultiplied-alpha surface: untouched (alpha 0) pixels let the DWM glass show through.
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = W;
    bi.bmiHeader.biHeight = -H;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp || !bits) { if (bmp) DeleteObject(bmp); DeleteDC(mem); return; }
    HGDIOBJ old = SelectObject(mem, bmp);
    memset(bits, 0, static_cast<size_t>(W) * H * 4);

    const RECT& c = g_centerRc;
    {
        G::Bitmap gb(W, H, W * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(bits));
        G::Graphics g(&gb);
        SmoothAA(g);
        g.SetTextRenderingHint(G::TextRenderingHintAntiAliasGridFit);

        // glass tint and the soft diagonal sheen Aero put across the frame
        G::SolidBrush tint(A(112, 255, 255, 255));
        g.FillRectangle(&tint, 0, 0, W, H);
        {
            G::PointF a[4] = { G::PointF(0, 0), G::PointF(W * 0.46f, 0), G::PointF(W * 0.20f, static_cast<float>(g_hdrH)), G::PointF(0, static_cast<float>(g_hdrH)) };
            G::SolidBrush sh1(A(46, 255, 255, 255));
            g.FillPolygon(&sh1, a, 4);
            G::PointF b[4] = { G::PointF(W * 0.62f, 0), G::PointF(W * 0.80f, 0), G::PointF(W * 0.54f, static_cast<float>(g_hdrH)), G::PointF(W * 0.40f, static_cast<float>(g_hdrH)) };
            G::SolidBrush sh2(A(30, 255, 255, 255));
            g.FillPolygon(&sh2, b, 4);
        }

        // header text with the white glow Aero put behind caption text
        {
            G::FontFamily ff(L"Segoe UI");
            G::Font tf(&ff, static_cast<float>(S(21)), G::FontStyleBold, G::UnitPixel);
            G::Font sf(&ff, static_cast<float>(S(12)), G::FontStyleRegular, G::UnitPixel);
            const G::PointF tp(static_cast<float>(S(16)), static_cast<float>(S(6)));
            const G::PointF sp(static_cast<float>(S(17)), static_cast<float>(S(34)));
            G::SolidBrush glow(A(70, 255, 255, 255)), ink(A(255, 16, 36, 64)), ink2(A(255, 52, 72, 100));
            for (int dy = -2; dy <= 2; ++dy)
                for (int dx = -2; dx <= 2; ++dx) {
                    if (!dx && !dy) continue;
                    g.DrawString(L"MW32011NCP", -1, &tf, G::PointF(tp.X + dx, tp.Y + dy), &glow);
                    g.DrawString(L"Configurator  -  Native Community Patches for Call of Duty: Modern Warfare 3", -1, &sf, G::PointF(sp.X + dx * 0.6f, sp.Y + dy * 0.6f), &glow);
                }
            g.DrawString(L"MW32011NCP", -1, &tf, tp, &ink);
            g.DrawString(L"Configurator  -  Native Community Patches for Call of Duty: Modern Warfare 3", -1, &sf, sp, &ink2);

            const int d = DirtyCount();
            const std::wstring state = d ? ::W(std::to_string(d) + " unsaved change" + (d == 1 ? "" : "s")) : L"All changes saved";
            G::Font stf(&ff, static_cast<float>(S(13)), G::FontStyleBold, G::UnitPixel);
            G::RectF bound;
            g.MeasureString(state.c_str(), -1, &stf, G::PointF(0, 0), &bound);
            const float tx = static_cast<float>(W - S(22)) - bound.Width, ty = static_cast<float>(S(22));
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    if (dx || dy) g.DrawString(state.c_str(), -1, &stf, G::PointF(tx + dx, ty + dy), &glow);
            g.DrawString(state.c_str(), -1, &stf, G::PointF(tx, ty), &ink);
            const float ds = static_cast<float>(S(12));
            G::GraphicsPath dp;
            dp.AddEllipse(tx - ds - S(8), ty + S(2), ds, ds);
            G::LinearGradientBrush db(G::PointF(0, ty), G::PointF(0, ty + ds + S(2)), d ? A(255, 255, 206, 110) : A(255, 130, 214, 104),
                d ? A(255, 232, 130, 20) : A(255, 44, 150, 36));
            g.FillPath(&db, &dp);
            G::Pen dr(d ? A(255, 190, 96, 10) : A(255, 36, 116, 28), 1.0f);
            g.DrawPath(&dr, &dp);
        }

        // opaque content area: toolbar, body, bottom command bar
        const int cL = c.left, cT = c.top, cR = c.right, cB = c.bottom;
        const int tL = g_toolRc.left, tT = g_toolRc.top, tR = g_toolRc.right, tB = g_toolRc.bottom;
        const int bL = g_barRc.left, bT = g_barRc.top, bR = g_barRc.right, bB = g_barRc.bottom;
        const int nR = g_navRc.right, nT = g_navRc.top, nB = g_navRc.bottom;
        G::SolidBrush white(A(255, 255, 255, 255)), bar(A(255, GetRValue(kBarRgb), GetGValue(kBarRgb), GetBValue(kBarRgb)));
        g.FillRectangle(&white, cL, cT, cR - cL, cB - cT);
        g.FillRectangle(&bar, tL, tT, tR - tL, tB - tT);
        g.FillRectangle(&bar, bL, bT, bR - bL, bB - bT);
        G::Pen sep(A(255, 205, 213, 227), 1.0f), hi(A(255, 255, 255, 255), 1.0f), edge(A(255, 168, 180, 200), 1.0f);
        g.DrawLine(&sep, cL, tB - 1, cR, tB - 1);
        g.DrawLine(&sep, cL, bT, cR, bT);
        g.DrawLine(&hi, cL, bT + 1, cR, bT + 1);
        g.DrawLine(&edge, nR, nT, nR, nB);

        // search box with a magnifier
        {
            const float x = static_cast<float>(g_searchRc.left), y = static_cast<float>(g_searchRc.top);
            const float w = static_cast<float>(g_searchRc.right - g_searchRc.left), h = static_cast<float>(g_searchRc.bottom - g_searchRc.top);
            G::GraphicsPath p;
            RoundPath(p, x + 0.5f, y + 0.5f, w - 1, h - 1, static_cast<float>(S(3)));
            g.FillPath(&white, &p);
            G::Pen rim(A(255, 171, 173, 179), 1.0f);
            g.DrawPath(&rim, &p);
            G::Pen mag(A(255, 96, 128, 168), 1.6f);
            mag.SetEndCap(G::LineCapRound);
            const float cx = x + h * 0.48f, cy = y + h * 0.44f, r = h * 0.17f;
            g.DrawEllipse(&mag, cx - r, cy - r, r * 2, r * 2);
            g.DrawLine(&mag, cx + r * 0.72f, cy + r * 0.72f, cx + r * 1.7f, cy + r * 1.7f);
        }

        // outline around the content area, on the glass just outside it
        G::Pen outer(A(190, 20, 38, 66), 1.0f), inner(A(170, 255, 255, 255), 1.0f);
        g.DrawRectangle(&outer, cL - 1, cT - 1, cR - cL + 1, cB - cT + 1);
        g.DrawRectangle(&inner, cL - 2, cT - 2, cR - cL + 3, cB - cT + 3);
    }
    DrawTxt(mem, g_font, RGB(40, 56, 80), g_statusText, g_statusRc, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);

    // GDI text left alpha 0 inside the opaque content area: make that area fully opaque.
    {
        BYTE* px = static_cast<BYTE*>(bits);
        for (int y = std::max<LONG>(0, c.top); y < std::min<LONG>(H, c.bottom); ++y) {
            DWORD* row = reinterpret_cast<DWORD*>(px + static_cast<size_t>(y) * W * 4);
            for (int x = std::max<LONG>(0, c.left); x < std::min<LONG>(W, c.right); ++x) row[x] |= 0xFF000000u;
        }
    }
    BitBlt(dc, 0, 0, W, H, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
}

// Push buttons and check boxes are drawn here (NM_CUSTOMDRAW): the controls still behave normally.
LRESULT DrawButtonCD(NMCUSTOMDRAW* nm, bool inPage)
{
    if (nm->dwDrawStage != CDDS_PREPAINT) return CDRF_DODEFAULT;
    HWND b = nm->hdr.hwndFrom;
    const int id = static_cast<int>(nm->hdr.idFrom);
    const RECT rc = nm->rc;
    const int w = rc.right - rc.left, h = rc.bottom - rc.top;
    MemDC m(nm->hdc, w, h);
    {
        HBRUSH bk = CreateSolidBrush(inPage ? RGB(255, 255, 255) : kBarRgb);
        RECT all = { 0, 0, w, h };
        FillRect(m.dc, &all, bk);
        DeleteObject(bk);
    }
    const bool hot = (nm->uItemState & CDIS_HOT) != 0, down = (nm->uItemState & CDIS_SELECTED) != 0;
    const bool dis = (nm->uItemState & CDIS_DISABLED) != 0, focus = (nm->uItemState & CDIS_FOCUS) != 0;
    char text[160] = {};
    GetWindowTextA(b, text, sizeof(text));
    const DWORD style = GetWindowLongA(b, GWL_STYLE) & BS_TYPEMASK;
    G::Graphics g(m.dc);
    SmoothAA(g);
    if (style == BS_AUTOCHECKBOX) {
        const bool checked = SendMessageA(b, BM_GETCHECK, 0, 0) == BST_CHECKED;
        const float s = static_cast<float>(S(14)), x = 2.0f, y = std::floor((h - s) / 2.0f);
        if (down) FlatBox(g, x, y, s, s, 2, A(255, 196, 229, 246), A(255, 226, 244, 252), A(255, 44, 98, 139), false);
        else if (hot) FlatBox(g, x, y, s, s, 2, A(255, 214, 238, 252), A(255, 240, 250, 255), A(255, 60, 127, 177), false);
        else FlatBox(g, x, y, s, s, 2, A(255, 228, 232, 238), A(255, 255, 255, 255), dis ? A(255, 188, 192, 200) : A(255, 141, 142, 143), false);
        if (checked) {
            G::Pen pen(dis ? A(255, 150, 156, 168) : A(255, 36, 62, 112), std::max(1.8f, s / 6.0f));
            pen.SetStartCap(G::LineCapRound);
            pen.SetEndCap(G::LineCapRound);
            pen.SetLineJoin(G::LineJoinRound);
            G::PointF pts[3] = { G::PointF(x + s * 0.22f, y + s * 0.54f), G::PointF(x + s * 0.43f, y + s * 0.74f), G::PointF(x + s * 0.80f, y + s * 0.24f) };
            g.DrawLines(&pen, pts, 3);
        }
        if (focus && !dis) {
            G::Pen fp(A(255, 60, 127, 177), 1.0f);
            fp.SetDashStyle(G::DashStyleDot);
            g.DrawRectangle(&fp, x - 2, y - 2, s + 3, s + 3);
        }
        g.Flush(G::FlushIntentionSync);
        RECT tr = { static_cast<int>(x + s) + S(8), 0, w, h };
        const bool inPageKey = inPage && id >= ID_CTL_BASE && id < ID_HELP_BASE;
        DrawTxt(m.dc, inPageKey ? g_fontKey : g_font, dis ? RGB(131, 131, 131) : RGB(30, 40, 56), text, tr, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    } else {
        const bool primary = id == ID_SAVE && !dis;
        G::Color c0, c1, c2, c3, rim;
        if (dis) { c0 = c1 = c2 = c3 = A(255, 244, 244, 244); rim = A(255, 173, 178, 189); }
        else if (down) { c0 = A(255, 229, 244, 252); c1 = A(255, 196, 229, 246); c2 = A(255, 166, 213, 240); c3 = A(255, 146, 200, 230); rim = A(255, 44, 98, 139); }
        else if (hot) { c0 = A(255, 235, 246, 253); c1 = A(255, 220, 240, 252); c2 = A(255, 190, 230, 253); c3 = A(255, 167, 217, 245); rim = A(255, 60, 127, 177); }
        else { c0 = A(255, 242, 242, 242); c1 = A(255, 235, 235, 235); c2 = A(255, 221, 221, 221); c3 = A(255, 207, 207, 207); rim = primary ? A(255, 60, 127, 177) : A(255, 112, 112, 112); }
        FlatBox(g, 0, 0, static_cast<float>(w), static_cast<float>(h), static_cast<float>(S(3)), c0, c1, c2, c3, rim);
        if (primary && !hot && !down) { // the default button glows blue, as in Windows 7
            G::GraphicsPath gp;
            RoundPath(gp, 1.5f, 1.5f, static_cast<float>(w - 3), static_cast<float>(h - 3), static_cast<float>(S(3)));
            G::Pen gl(A(190, 112, 210, 248), 1.5f);
            g.DrawPath(&gl, &gp);
        }
        if (focus && !dis) {
            G::Pen fp(A(150, 0, 0, 0), 1.0f);
            fp.SetDashStyle(G::DashStyleDot);
            g.DrawRectangle(&fp, 3, 3, w - 7, h - 7);
        }
        g.Flush(G::FlushIntentionSync);
        RECT tr = { 0, down ? 1 : 0, w, h + (down ? 1 : 0) };
        DrawTxt(m.dc, g_font, dis ? RGB(131, 131, 131) : RGB(0, 0, 0), text, tr, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
    }
    BitBlt(nm->hdc, rc.left, rc.top, w, h, m.dc, 0, 0, SRCCOPY);
    return CDRF_SKIPDEFAULT;
}

// ---- Saving --------------------------------------------------------------------------------------------

bool WriteRow(Row& r)
{
    if (!WritePrivateProfileStringA(r.section.c_str(), r.key.c_str(), r.cur.c_str(), g_iniPath.c_str())) return false;
    r.orig = r.cur;
    return true;
}

// mw32011ncptest.ini (2026-12-15): same directory as the real config, same format -- forward-declared here,
// defined after SaveAll() below (which it calls).
std::string TestConfigPath();
bool SaveAsTestConfig();

bool SaveAll()
{
    SyncFromControls();
    for (const Row& r : g_rows) {
        if (Invalid(r)) {
            const std::string msg = r.key + " needs a number, but it is set to \"" + r.cur + "\". Fix it (it is outlined in red) before saving.";
            MessageBoxA(g_main, msg.c_str(), "MW32011NCP Configurator", MB_ICONWARNING);
            SetStatus("Not saved: " + r.key + " is not a number.");
            return false;
        }
    }
    int failed = 0;
    for (Row& r : g_rows) if (r.Dirty() && !WriteRow(r)) ++failed;
    if (failed) {
        MessageBoxA(g_main, "Could not write the config file. Check that it is not read-only and that the game folder is writable.",
            "MW32011NCP Configurator", MB_ICONERROR);
    }
    UpdateTitle();
    SetStatus(failed ? "Save failed." : "Saved. A running game applies most changes within about a second.");
    return failed == 0;
}

std::string TestConfigPath() { return g_gameDir + "\\mw32011ncptest.ini"; }

// "Save as Test Config": writes the current in-memory values into mw32011ncptest.ini instead of the real config,
// seeding it as a full copy of the real file first if it doesn't exist yet -- the mod picks it up and shows the
// TEST CONFIG notice on screen for as long as it's there. Always goes through g_iniPath (WriteRow's only target),
// so it's redirected for the one save and restored immediately after, same as every other save path.
bool SaveAsTestConfig()
{
    const std::string testPath = TestConfigPath();
    if (!FileExists(testPath) && !CopyFileA(g_iniPath.c_str(), testPath.c_str(), FALSE)) {
        MessageBoxA(g_main, "Could not create mw32011ncptest.ini next to your real config.", "MW32011NCP Configurator", MB_ICONERROR);
        return false;
    }
    const std::string realPath = g_iniPath;
    g_iniPath = testPath;
    const bool ok = SaveAll();
    g_iniPath = realPath;
    if (ok) {
        MessageBoxA(g_main,
            "Saved to mw32011ncptest.ini. The game uses this file instead of your real config for as long as it "
            "exists -- it shows a TEST CONFIG notice on screen while active.\n\n"
            "Delete mw32011ncptest.ini (or use Save here, which removes it with confirmation) when you're done testing.",
            "MW32011NCP Configurator", MB_ICONINFORMATION);
    }
    return ok;
}

// Normal Save, aware of a test config: saving the real settings while mw32011ncptest.ini exists would otherwise
// leave it silently shadowing whatever was just saved -- confirm, then remove it, before writing main.
bool SaveAllAwareOfTestConfig()
{
    const std::string testPath = TestConfigPath();
    if (FileExists(testPath) && g_iniPath != testPath) {
        const int r = MessageBoxA(g_main,
            "A test config (mw32011ncptest.ini) is active -- the game is using it instead of your real settings.\n\n"
            "Saving here will delete mw32011ncptest.ini and go back to your real config. Continue?",
            "MW32011NCP Configurator", MB_ICONWARNING | MB_YESNO);
        if (r != IDYES) {
            SetStatus("Not saved: a test config is still active.");
            return false;
        }
        if (!DeleteFileA(testPath.c_str())) {
            MessageBoxA(g_main, "Could not remove mw32011ncptest.ini. Remove it by hand, then save again.",
                "MW32011NCP Configurator", MB_ICONERROR);
            return false;
        }
    }
    return SaveAll();
}

void Revert()
{
    for (Row& r : g_rows) { r.cur = r.orig; r.ctl = nullptr; } // no control: BuildPage must not read the old values back
    const int pos = CurrentScroll();
    BuildPage();
    ScrollTo(pos);
    SetStatus("Reverted to the last saved values.");
}

void CommitOne(int idx)
{
    if (idx < 0 || idx >= static_cast<int>(g_rows.size())) return;
    Row& r = g_rows[static_cast<size_t>(idx)];
    r.cur = ReadControl(r);
    if (SendMessageA(g_chkLive, BM_GETCHECK, 0, 0) == BST_CHECKED && r.Dirty()) {
        if (Invalid(r)) SetStatus(r.key + " is not a number; not applied.");
        else if (WriteRow(r)) SetStatus("Applied " + r.key + " = " + r.cur);
        else SetStatus("Could not write the config file.");
    }
    UpdateTitle();
}

// Applies preset `p` to the rows it covers (only keys the file has), saving them at once when "Apply changes instantly" is on.
void ApplyPreset(int p)
{
    if (p < 0 || p >= kPresetCount) return;
    SyncFromControls();
    const bool live = SendMessageA(g_chkLive, BM_GETCHECK, 0, 0) == BST_CHECKED;
    int changed = 0;
    for (const PresetVal& pv : kPresetVals) {
        const int i = FindVideoRow(pv.key);
        if (i < 0) continue;
        Row& r = g_rows[static_cast<size_t>(i)];
        if (!SameValue(r.cur, pv.v[p])) { r.cur = pv.v[p]; ++changed; }
        r.ctl = nullptr; // BuildPage must not read the old control value back
        if (live && r.Dirty() && !Invalid(r)) WriteRow(r);
    }
    const int pos = CurrentScroll();
    BuildPage();
    ScrollTo(pos);
    SetStatus(std::string("Preset \"") + kPresetName[p] + "\": " + std::to_string(changed) + " setting(s) changed" +
              (live ? " and applied." : ". Save to keep them."));
}

// "Set it" / "Reset to default": changes another (or this) setting from a link on a card.
void ApplyLink(int rowIdx, const std::string& val)
{
    if (rowIdx < 0 || rowIdx >= static_cast<int>(g_rows.size())) return;
    SyncFromControls();
    Row& t = g_rows[static_cast<size_t>(rowIdx)];
    t.cur = val;
    t.ctl = nullptr;
    std::string note = "Set " + t.key + " = " + Display(t, val);
    if (SendMessageA(g_chkLive, BM_GETCHECK, 0, 0) == BST_CHECKED && t.Dirty()) {
        if (WriteRow(t)) note += " (applied)";
    }
    const int pos = CurrentScroll();
    BuildPage();
    ScrollTo(pos);
    SetStatus(note);
}

void OpenPath(const std::string& p, const char* verb = "open")
{
    ShellExecuteA(g_main, verb, p.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// The clickable link under the point (page client coordinates), or false.
bool LinkAt(POINT pt, int* row, std::string* val)
{
    const int sc = CurrentScroll();
    for (const Item& it : g_items) {
        if (it.type != 1) continue;
        if (pt.y + sc < it.card.top || pt.y + sc > it.card.bottom) continue;
        std::vector<LineDraw> lines;
        BuildLines(g_rows[static_cast<size_t>(it.row)], it.help, lines);
        for (const LineDraw& L : lines) {
            if (L.link.empty()) continue;
            RECT kr = L.linkRc;
            OffsetRect(&kr, 0, -sc);
            if (PtInRect(&kr, pt)) { *row = L.linkRow; *val = L.linkVal; return true; }
        }
    }
    return false;
}

// ---- Window procedures ------------------------------------------------------------------------------

LRESULT CALLBACK PageProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        PaintPage(dc, ps.rcPaint);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_NOTIFY:
        if (reinterpret_cast<NMHDR*>(l)->code == NM_CUSTOMDRAW) return DrawButtonCD(reinterpret_cast<NMCUSTOMDRAW*>(l), true);
        break;
    case WM_COMMAND: {
        const int id = LOWORD(w), code = HIWORD(w);
        if (id == ID_PRESET_COMBO && code == CBN_SELCHANGE) {
            const int sel = static_cast<int>(SendMessageA(reinterpret_cast<HWND>(l), CB_GETCURSEL, 0, 0));
            if (sel >= 0 && sel < kPresetCount) { g_presetSel = sel; SyncFromControls(); const int pos = CurrentScroll(); BuildPage(); ScrollTo(pos); }
            return 0;
        }
        if (id == ID_PRESET_APPLY && code == BN_CLICKED) { ApplyPreset(g_presetSel); return 0; }
        if (id >= ID_CTL_BASE && id < ID_HELP_BASE) {
            const Row& r = g_rows[static_cast<size_t>(id - ID_CTL_BASE)];
            const bool commit = (r.kind == Kind::Check && code == BN_CLICKED) || (r.kind == Kind::Combo && code == CBN_SELCHANGE) ||
                                (r.kind == Kind::Edit && code == EN_KILLFOCUS);
            if (commit) CommitOne(id - ID_CTL_BASE);
            else if (r.kind == Kind::Edit && code == EN_CHANGE) { g_rows[static_cast<size_t>(id - ID_CTL_BASE)].cur = ReadControl(r); UpdateTitle(); }
        }
        return 0;
    }
    case WM_CTLCOLOREDIT: {
        const int id = GetDlgCtrlID(reinterpret_cast<HWND>(l));
        HDC dc = reinterpret_cast<HDC>(w);
        HBRUSH br = g_brWhite;
        COLORREF bk = RGB(255, 255, 255);
        if (id >= ID_CTL_BASE && id < ID_HELP_BASE) {
            const Row& r = g_rows[static_cast<size_t>(id - ID_CTL_BASE)];
            if (Invalid(r)) { br = g_brBad; bk = RGB(255, 232, 232); }
            else if (OutOfRange(r)) { br = g_brWarn; bk = RGB(255, 246, 220); }
        }
        SetBkColor(dc, bk);
        SetTextColor(dc, RGB(31, 59, 87));
        return reinterpret_cast<LRESULT>(br);
    }
    case WM_LBUTTONDOWN: {
        POINT pt = { static_cast<short>(LOWORD(l)), static_cast<short>(HIWORD(l)) };
        int row;
        std::string val;
        if (LinkAt(pt, &row, &val)) ApplyLink(row, val);
        return 0;
    }
    case WM_SETCURSOR: {
        POINT pt;
        GetCursorPos(&pt);
        ScreenToClient(h, &pt);
        int row;
        std::string val;
        if (LOWORD(l) == HTCLIENT && LinkAt(pt, &row, &val)) {
            SetCursor(LoadCursor(nullptr, IDC_HAND));
            return TRUE;
        }
        break;
    }
    case WM_VSCROLL: {
        SCROLLINFO si = { sizeof(si), SIF_ALL };
        GetScrollInfo(h, SB_VERT, &si);
        int pos = si.nPos;
        switch (LOWORD(w)) {
        case SB_LINEUP: pos -= S(30); break;
        case SB_LINEDOWN: pos += S(30); break;
        case SB_PAGEUP: pos -= static_cast<int>(si.nPage); break;
        case SB_PAGEDOWN: pos += static_cast<int>(si.nPage); break;
        case SB_THUMBTRACK: pos = si.nTrackPos; break;
        case SB_TOP: pos = 0; break;
        case SB_BOTTOM: pos = si.nMax; break;
        }
        ScrollTo(pos);
        return 0;
    }
    case WM_MOUSEWHEEL:
        ScrollTo(CurrentScroll() - GET_WHEEL_DELTA_WPARAM(w) * S(60) / WHEEL_DELTA);
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

void Layout()
{
    RECT rc;
    GetClientRect(g_main, &rc);
    const int edge = S(8), pad = S(12);
    g_hdrH = S(62);
    g_centerRc = { edge, g_hdrH, rc.right - edge, rc.bottom - edge };
    const int toolH = S(46), barH = S(54), navW = S(188);
    g_toolRc = { g_centerRc.left, g_centerRc.top, g_centerRc.right, g_centerRc.top + toolH };
    g_barRc = { g_centerRc.left, g_centerRc.bottom - barH, g_centerRc.right, g_centerRc.bottom };
    const int bodyTop = g_toolRc.bottom, bodyH = std::max(10, static_cast<int>(g_barRc.top) - bodyTop);

    const int sh = S(28), sy = g_toolRc.top + (toolH - sh) / 2;
    g_searchRc = { g_centerRc.left + pad, sy, g_centerRc.left + pad + S(340), sy + sh };
    const int editH = FontH(g_font);
    MoveWindow(g_search, g_searchRc.left + S(32), sy + (sh - editH) / 2, g_searchRc.right - g_searchRc.left - S(32) - S(10), editH, TRUE);
    MoveWindow(g_chkDev, g_searchRc.right + S(18), g_toolRc.top + (toolH - S(24)) / 2, S(240), S(24), TRUE);

    g_navRc = { g_centerRc.left, bodyTop, g_centerRc.left + navW, bodyTop + bodyH };
    g_pageRc = { g_navRc.right + 1, bodyTop, g_centerRc.right, bodyTop + bodyH };
    MoveWindow(g_nav, g_navRc.left, g_navRc.top, navW, bodyH, TRUE);
    MoveWindow(g_page, g_pageRc.left, g_pageRc.top, g_pageRc.right - g_pageRc.left, bodyH, TRUE);

    const int bh = S(28), by = g_barRc.top + (barH - bh) / 2;
    MoveWindow(g_btnSave, g_centerRc.left + pad, by, S(96), bh, TRUE);
    MoveWindow(g_btnRevert, g_centerRc.left + pad + S(104), by, S(96), bh, TRUE);
    MoveWindow(g_btnTestConfig, g_centerRc.left + pad + S(208), by, S(144), bh, TRUE);
    MoveWindow(g_chkLive, g_centerRc.left + pad + S(360), by + S(2), S(200), S(24), TRUE);
    const int right1 = g_centerRc.right - pad - S(124), right2 = right1 - S(8) - S(140);
    MoveWindow(g_btnLog, right1, by, S(124), bh, TRUE);
    MoveWindow(g_btnFolder, right2, by, S(140), bh, TRUE);
    g_statusRc = { g_centerRc.left + pad + S(574), by, right2 - S(14), by + bh };
    if (g_statusRc.right < g_statusRc.left + S(60)) g_statusRc.right = g_statusRc.left + S(60);

    // the glass frame: header on top, thin borders on the other sides
    const MARGINS mg = { edge, edge, g_hdrH, edge };
    DwmExtendFrameIntoClientArea(g_main, &mg);
    if (!g_rows.empty()) BuildPage();
    InvalidateRect(g_main, nullptr, FALSE);
}

HWND Child(const char* cls, const char* text, DWORD style, int id, DWORD ex = 0)
{
    HWND c = CreateWindowExA(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_main, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        GetModuleHandleA(nullptr), nullptr);
    SendMessageA(c, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    return c;
}

LRESULT CALLBACK NavSub(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR)
{
    switch (m) {
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT t = { sizeof(t), TME_LEAVE, h, 0 };
        TrackMouseEvent(&t);
        const LRESULT r = SendMessageA(h, LB_ITEMFROMPOINT, 0, MAKELPARAM(LOWORD(l), HIWORD(l)));
        const int idx = HIWORD(r) ? -1 : static_cast<int>(LOWORD(r));
        if (idx != g_navHot) { g_navHot = idx; InvalidateRect(h, nullptr, FALSE); }
        break;
    }
    case WM_MOUSELEAVE:
        g_navHot = -1;
        InvalidateRect(h, nullptr, FALSE);
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(h, NavSub, 1);
        break;
    }
    return DefSubclassProc(h, m, w, l);
}

void DrawNavItem(const DRAWITEMSTRUCT* d)
{
    if (d->itemID == static_cast<UINT>(-1)) return;
    char t[128] = {};
    SendMessageA(g_nav, LB_GETTEXT, d->itemID, reinterpret_cast<LPARAM>(t));
    const int w = d->rcItem.right - d->rcItem.left, h = d->rcItem.bottom - d->rcItem.top;
    MemDC m(d->hDC, w, h);
    {
        RECT all = { 0, 0, w, h };
        FillRect(m.dc, &all, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
    }
    G::Graphics g(m.dc);
    SmoothAA(g);
    const bool sel = (d->itemState & ODS_SELECTED) != 0, hot = static_cast<int>(d->itemID) == g_navHot;
    const float bx = static_cast<float>(S(4)), by = static_cast<float>(S(2)), bw = static_cast<float>(w - S(8)), bh = static_cast<float>(h - S(4));
    if (sel) FlatBox(g, bx, by, bw, bh, static_cast<float>(S(3)), A(255, 224, 238, 253), A(255, 193, 219, 252), A(255, 125, 162, 206));
    else if (hot) FlatBox(g, bx, by, bw, bh, static_cast<float>(S(3)), A(255, 251, 252, 254), A(255, 235, 243, 253), A(255, 184, 214, 251));
    if (SectionDirty(t)) {
        G::SolidBrush dot(A(255, 242, 150, 30));
        g.FillEllipse(&dot, static_cast<float>(w - S(24)), static_cast<float>(h / 2 - S(4)), static_cast<float>(S(8)), static_cast<float>(S(8)));
    }
    g.Flush(G::FlushIntentionSync);
    RECT tr = { S(16), 0, w - S(30), h };
    DrawTxt(m.dc, g_font, RGB(0, 0, 0), t, tr, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    BitBlt(d->hDC, d->rcItem.left, d->rcItem.top, w, h, m.dc, 0, 0, SRCCOPY);
}

HICON MakeOrbIcon(int size)
{
    G::Bitmap bmp(size, size, PixelFormat32bppARGB);
    {
        G::Graphics g(&bmp);
        g.SetSmoothingMode(G::SmoothingModeAntiAlias);
        g.Clear(G::Color(0, 0, 0, 0));
        Orb(g, 1, 1, static_cast<float>(size - 2));
    }
    HICON ic = nullptr;
    bmp.GetHICON(&ic);
    return ic;
}

LRESULT CALLBACK MainProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_CREATE: {
        g_main = h;
        g_dpi = GetDpiForWindow(h);
        LOGFONTA lf = {};
        lf.lfHeight = -MulDiv(9, g_dpi, 72);
        lf.lfWeight = FW_NORMAL;
        lf.lfCharSet = DEFAULT_CHARSET;
        lf.lfQuality = CLEARTYPE_NATURAL_QUALITY;
        strcpy_s(lf.lfFaceName, "Segoe UI");
        g_font = CreateFontIndirectA(&lf);
        lf.lfWeight = FW_SEMIBOLD;
        g_fontKey = CreateFontIndirectA(&lf);
        lf.lfHeight = -MulDiv(11, g_dpi, 72);
        lf.lfWeight = FW_BOLD;
        g_fontBold = CreateFontIndirectA(&lf);
        lf.lfHeight = -MulDiv(8, g_dpi, 72) - 1;
        lf.lfWeight = FW_SEMIBOLD;
        g_fontSmall = CreateFontIndirectA(&lf);
        lf.lfWeight = FW_NORMAL;
        lf.lfUnderline = TRUE;
        g_fontLink = CreateFontIndirectA(&lf);
        g_brPanel = CreateSolidBrush(RGB(255, 255, 255));
        g_brWhite = CreateSolidBrush(RGB(255, 255, 255));
        g_brBad = CreateSolidBrush(RGB(255, 232, 232));
        g_brWarn = CreateSolidBrush(RGB(255, 246, 220));

        g_search = Child("EDIT", "", ES_AUTOHSCROLL | WS_TABSTOP, ID_SEARCH);
        SendMessageA(g_search, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Search all settings..."));
        g_chkDev = Child("BUTTON", "Show developer settings", BS_AUTOCHECKBOX | WS_TABSTOP, ID_DEV);
        g_nav = Child("LISTBOX", "", LBS_NOTIFY | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | WS_VSCROLL | WS_TABSTOP, ID_NAV);
        SetWindowTheme(g_nav, L"Explorer", nullptr);
        SetWindowSubclass(g_nav, NavSub, 1, 0);
        g_page = CreateWindowExA(0, "NcpPage", "", WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_CLIPCHILDREN, 0, 0, 10, 10, h, nullptr,
            GetModuleHandleA(nullptr), nullptr);
        SetWindowTheme(g_page, L"Explorer", nullptr);
        g_btnSave = Child("BUTTON", "Save", BS_PUSHBUTTON | WS_TABSTOP, ID_SAVE);
        g_btnRevert = Child("BUTTON", "Revert", BS_PUSHBUTTON | WS_TABSTOP, ID_REVERT);
        g_btnTestConfig = Child("BUTTON", "Save as Test Config", BS_PUSHBUTTON | WS_TABSTOP, ID_SAVE_TEST);
        g_chkLive = Child("BUTTON", "Apply changes instantly", BS_AUTOCHECKBOX | WS_TABSTOP, ID_LIVE);
        g_btnFolder = Child("BUTTON", "Open game folder", BS_PUSHBUTTON | WS_TABSTOP, ID_FOLDER);
        g_btnLog = Child("BUTTON", "Open mod log", BS_PUSHBUTTON | WS_TABSTOP, ID_LOG);
        RebuildNav();

        g_icon = MakeOrbIcon(32);
        SendMessageA(h, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(g_icon));
        SendMessageA(h, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(MakeOrbIcon(16)));
        const int backdrop = 3; // DWMSBT_TRANSIENTWINDOW: the see-through glass behind the frame
        DwmSetWindowAttribute(h, 38 /*DWMWA_SYSTEMBACKDROP_TYPE*/, &backdrop, sizeof(backdrop));
        const BOOL dark = FALSE;
        DwmSetWindowAttribute(h, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        PaintMain(dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SIZE:
        if (g_page) Layout();
        return 0;
    case WM_DPICHANGED: {
        g_dpi = HIWORD(w);
        const RECT* r = reinterpret_cast<const RECT*>(l);
        SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_GETMINMAXINFO: {
        auto* mm = reinterpret_cast<MINMAXINFO*>(l);
        mm->ptMinTrackSize = { S(860), S(520) };
        return 0;
    }
    case WM_MEASUREITEM: {
        auto* mi = reinterpret_cast<MEASUREITEMSTRUCT*>(l);
        if (mi->CtlID == ID_NAV) { mi->itemHeight = static_cast<UINT>(S(34)); return TRUE; }
        break;
    }
    case WM_DRAWITEM: {
        auto* di = reinterpret_cast<DRAWITEMSTRUCT*>(l);
        if (di->CtlID == ID_NAV) { DrawNavItem(di); return TRUE; }
        break;
    }
    case WM_NOTIFY:
        if (reinterpret_cast<NMHDR*>(l)->code == NM_CUSTOMDRAW) return DrawButtonCD(reinterpret_cast<NMCUSTOMDRAW*>(l), false);
        break;
    case WM_CTLCOLORLISTBOX:
        if (reinterpret_cast<HWND>(l) == g_nav) return reinterpret_cast<LRESULT>(g_brPanel);
        break;
    case WM_CTLCOLOREDIT: {
        HDC dc = reinterpret_cast<HDC>(w);
        SetBkColor(dc, RGB(255, 255, 255));
        SetTextColor(dc, RGB(20, 30, 46));
        static HBRUSH br = CreateSolidBrush(RGB(255, 255, 255));
        return reinterpret_cast<LRESULT>(br);
    }
    case WM_MOUSEWHEEL:
        return SendMessageA(g_page, m, w, l);
    case WM_COMMAND: {
        const int id = LOWORD(w), code = HIWORD(w);
        switch (id) {
        case ID_NAV: if (code == LBN_SELCHANGE) { SetWindowTextA(g_search, ""); BuildPage(); } break;
        case ID_SEARCH: if (code == EN_CHANGE) BuildPage(); break;
        case ID_DEV: SyncFromControls(); RebuildNav(); BuildPage(); break;
        case ID_SAVE: SaveAllAwareOfTestConfig(); break;
        case ID_SAVE_TEST: SaveAsTestConfig(); break;
        case ID_REVERT: Revert(); break;
        case ID_FOLDER: OpenPath(g_gameDir); break;
        case ID_LOG: OpenPath(g_gameDir + "\\proxy_d3d9.log"); break;
        }
        return 0;
    }
    case WM_CLOSE: {
        SyncFromControls();
        if (DirtyCount()) {
            const int r = MessageBoxA(h, "You have unsaved changes. Save them before closing?", "MW32011NCP Configurator", MB_YESNOCANCEL | MB_ICONQUESTION);
            if (r == IDCANCEL) return 0;
            if (r == IDYES && !SaveAll()) return 0;
        }
        DestroyWindow(h);
        return 0;
    }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

} // namespace

int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPSTR cmd, int show)
{
    if (auto fn = reinterpret_cast<BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT)>(
            GetProcAddress(GetModuleHandleA("user32.dll"), "SetProcessDpiAwarenessContext")))
        fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES };
    InitCommonControlsEx(&icc);
    G::GdiplusStartupInput gsi;
    ULONG_PTR gdiToken = 0;
    G::GdiplusStartup(&gdiToken, &gsi, nullptr);

    std::string arg = cmd ? cmd : "";
    if (arg.size() > 1 && arg.front() == '"') arg = arg.substr(1, arg.find('"', 1) - 1);
    if (arg.rfind("--dump", 0) == 0) arg.clear();
    g_iniPath = FindIni(arg.c_str());
    if (g_iniPath.empty()) {
        MessageBoxA(nullptr,
            "Could not find mw3ncp_config.ini next to this program or in the Steam game folder.\n\n"
            "The mod creates the file the first time the game starts. If you have not run the game with the mod yet, do that first, "
            "or pick the file by hand on the next screen.",
            "MW32011NCP Configurator", MB_ICONINFORMATION);
        g_iniPath = BrowseForIni();
        if (g_iniPath.empty()) return 0;
    }
    g_gameDir = g_iniPath.substr(0, g_iniPath.find_last_of("\\/"));
    if (!LoadIni(g_iniPath) || g_rows.empty()) {
        MessageBoxA(nullptr, "The config file could not be read or has no settings.", "MW32011NCP Configurator", MB_ICONERROR);
        return 1;
    }
    Enrich();

    // Developer check: "--dump <file>" writes how every key was classified, then exits.
    if (const char* d = strstr(cmd ? cmd : "", "--dump ")) {
        FILE* f = nullptr;
        if (fopen_s(&f, d + 7, "w") == 0 && f) {
            for (const Row& r : g_rows) {
                fprintf(f, "%s/%s = %s  [%s]", r.section.c_str(), r.key.c_str(), r.cur.c_str(),
                    r.kind == Kind::Check ? "check" : r.kind == Kind::Combo ? "combo" : "edit");
                for (auto& o : r.opts) fprintf(f, " {%s=%s}", o.first.c_str(), o.second.c_str());
                if (r.hasDef) fprintf(f, " default=%s", r.defVal.c_str());
                if (r.hasRange) fprintf(f, " range=%s..%s", FmtNum(r.rmin).c_str(), FmtNum(r.rmax).c_str());
                for (auto& q : r.reqs) fprintf(f, " needs=%s=%s", g_rows[static_cast<size_t>(q.first)].key.c_str(), q.second.c_str());
                for (auto& t : r.tags) fprintf(f, " tag=%s", t.c_str());
                fprintf(f, "\n");
            }
            fclose(f);
        }
        return 0;
    }

    WNDCLASSA wc = {};
    wc.lpfnWndProc = PageProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = "NcpPage";
    RegisterClassA(&wc);
    wc.lpfnWndProc = MainProc;
    wc.lpszClassName = "NcpConfigurator";
    wc.style = CS_HREDRAW | CS_VREDRAW;
    RegisterClassA(&wc);

    HWND h = CreateWindowExA(0, "NcpConfigurator", "MW32011NCP Configurator", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
        1080, 780, nullptr, nullptr, inst, nullptr);
    if (!h) return 1;
    ShowWindow(h, show);
    BuildPage();
    SetStatus(g_iniPath);

    MSG msg;
    while (GetMessageA(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && (GetKeyState(VK_CONTROL) & 0x8000) && (msg.hwnd == g_main || IsChild(g_main, msg.hwnd))) {
            if (msg.wParam == 'S') { SaveAll(); continue; }
            if (msg.wParam == 'F') { SetFocus(g_search); SendMessageA(g_search, EM_SETSEL, 0, -1); continue; }
        }
        if (!IsDialogMessageA(g_main, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }
    G::GdiplusShutdown(gdiToken);
    return 0;
}
