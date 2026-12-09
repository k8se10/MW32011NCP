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
HWND g_main, g_nav, g_search, g_page, g_btnSave, g_btnRevert, g_btnFolder, g_btnLog, g_chkDev, g_chkLive;
HFONT g_font, g_fontBold, g_fontKey, g_fontSmall;
int g_dpi = 96;
int g_contentH = 0;
std::vector<std::string> g_sections;

int S(int v) { return MulDiv(v, g_dpi, 96); }

enum : int
{
    ID_NAV = 1, ID_SEARCH, ID_SAVE, ID_REVERT, ID_FOLDER, ID_LOG, ID_DEV, ID_LIVE,
    ID_CTL_BASE = 1000, ID_HELP_BASE = 6000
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

void Classify(Row& r)
{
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

// ---- Look: Frutiger Aero (glossy glass, sky and aqua gradients, bubbles) -----------------------------
// All drawing is GDI+ for shapes and GDI for text. Every non-interactive piece (cards, labels, help,
// links, tags) is painted by the page itself; only the real inputs are child windows.

namespace G = Gdiplus;

G::Color A(int a, int r, int g, int b) { return G::Color(static_cast<BYTE>(a), static_cast<BYTE>(r), static_cast<BYTE>(g), static_cast<BYTE>(b)); }
COLORREF Rgb(int r, int g, int b) { return RGB(r, g, b); }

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

// A glass pane: vertical gradient, a white gloss over the top half, a thin rim.
void Glass(G::Graphics& g, float x, float y, float w, float h, float r, G::Color top, G::Color bot, G::Color rim, int gloss = 110)
{
    if (w < 2 || h < 2) return;
    G::GraphicsPath p;
    RoundPath(p, x, y, w, h, r);
    G::LinearGradientBrush br(G::PointF(x, y), G::PointF(x, y + h + 0.01f), top, bot);
    g.FillPath(&br, &p);
    if (gloss > 0) {
        G::GraphicsPath gp;
        RoundPath(gp, x + 1, y + 1, w - 2, h * 0.5f, std::max(1.0f, r - 1));
        G::LinearGradientBrush gb(G::PointF(x, y), G::PointF(x, y + h * 0.55f), A(gloss, 255, 255, 255), A(gloss / 5, 255, 255, 255));
        g.FillPath(&gb, &gp);
    }
    G::Pen pen(rim, 1.0f);
    g.DrawPath(&pen, &p);
}

void Orb(G::Graphics& g, float x, float y, float s)
{
    G::GraphicsPath p;
    p.AddEllipse(x, y, s, s);
    G::LinearGradientBrush br(G::PointF(x, y), G::PointF(x, y + s), A(255, 120, 224, 246), A(255, 52, 176, 74));
    g.FillPath(&br, &p);
    G::GraphicsPath glow;
    glow.AddEllipse(x + s * 0.14f, y + s * 0.52f, s * 0.72f, s * 0.42f);
    G::LinearGradientBrush gl(G::PointF(x, y + s * 0.5f), G::PointF(x, y + s), A(0, 255, 255, 255), A(120, 220, 255, 190));
    g.FillPath(&gl, &glow);
    G::GraphicsPath gloss;
    gloss.AddEllipse(x + s * 0.12f, y + s * 0.04f, s * 0.76f, s * 0.5f);
    G::LinearGradientBrush gb(G::PointF(x, y), G::PointF(x, y + s * 0.55f), A(235, 255, 255, 255), A(40, 255, 255, 255));
    g.FillPath(&gb, &gloss);
    G::Pen rim(A(210, 20, 110, 150), std::max(1.0f, s / 28.0f));
    g.DrawEllipse(&rim, x, y, s, s);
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

// Sky to aqua to grass, with a few soap bubbles. Drawn in main-window client coordinates; children
// that need a see-through background call this with the viewport shifted.
void PaintBackdrop(HDC dc, int W, int H, int ox = 0, int oy = 0)
{
    G::Graphics g(dc);
    g.SetSmoothingMode(G::SmoothingModeAntiAlias);
    g.TranslateTransform(-static_cast<float>(ox), -static_cast<float>(oy));
    G::LinearGradientBrush sky(G::PointF(0, 0), G::PointF(0, static_cast<float>(H) + 0.01f), A(255, 150, 210, 244), A(255, 214, 240, 200));
    G::Color cols[4] = { A(255, 142, 206, 244), A(255, 214, 238, 252), A(255, 232, 246, 240), A(255, 205, 236, 190) };
    G::REAL pos[4] = { 0.0f, 0.30f, 0.62f, 1.0f };
    sky.SetInterpolationColors(cols, pos, 4);
    g.FillRectangle(&sky, -1, -1, W + 2, H + 2);

    struct Bubble { float fx, fy, fr; };
    static const Bubble bubbles[] = {
        { 0.05f, 0.90f, 0.085f }, { 0.12f, 0.97f, 0.045f }, { 0.94f, 0.16f, 0.060f }, { 0.97f, 0.80f, 0.100f },
        { 0.52f, 0.995f, 0.040f }, { 0.84f, 0.95f, 0.050f }, { 0.03f, 0.30f, 0.032f }, { 0.60f, 0.04f, 0.030f },
        { 0.30f, 0.02f, 0.045f }, { 0.78f, 0.03f, 0.028f },
    };
    const float base = static_cast<float>(std::min(W, H));
    for (const Bubble& b : bubbles) {
        const float r = b.fr * base, cx = b.fx * W, cy = b.fy * H;
        G::GraphicsPath p;
        p.AddEllipse(cx - r, cy - r, r * 2, r * 2);
        G::PathGradientBrush pg(&p);
        pg.SetCenterPoint(G::PointF(cx - r * 0.25f, cy - r * 0.3f));
        pg.SetCenterColor(A(120, 255, 255, 255));
        G::Color sur = A(36, 120, 200, 240);
        int n = 1;
        pg.SetSurroundColors(&sur, &n);
        g.FillPath(&pg, &p);
        G::Pen rim(A(130, 255, 255, 255), 1.2f);
        g.DrawEllipse(&rim, cx - r, cy - r, r * 2, r * 2);
        G::GraphicsPath hl;
        hl.AddEllipse(cx - r * 0.62f, cy - r * 0.78f, r * 0.8f, r * 0.42f);
        G::LinearGradientBrush hb(G::PointF(cx, cy - r), G::PointF(cx, cy - r * 0.3f), A(190, 255, 255, 255), A(0, 255, 255, 255));
        g.FillPath(&hb, &hl);
    }
}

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

bool SectionDirty(const std::string& s)
{
    for (const Row& r : g_rows) if (r.section == s && r.Dirty()) return true;
    return false;
}

// Layout state (main-window client coordinates) and look.
std::string g_statusText;
RECT g_statusRc, g_searchRc, g_navRc, g_pageRc;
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

    for (size_t i = 0; i < g_rows.size(); ++i) {
        Row& r = g_rows[i];
        if (r.section == "Developer" && !showDev) continue;
        if (filter.empty()) {
            if (r.section != section) continue;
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
    G::Color top = A(255, 255, 196, 98), bot = A(255, 232, 124, 18), rim = A(255, 196, 96, 10);
    if (text == "Campaign/Survival only") { top = A(255, 120, 214, 234); bot = A(255, 28, 146, 190); rim = A(255, 20, 118, 160); }
    else if (text == "RTX GPU") { top = A(255, 158, 226, 108); bot = A(255, 64, 160, 36); rim = A(255, 44, 124, 24); }
    const int w = TextW(g_fontSmall, text) + S(20);
    Glass(g, x, y, static_cast<float>(w), static_cast<float>(S(20)), static_cast<float>(S(10)), top, bot, rim, 120);
    g.Flush(G::FlushIntentionSync);
    RECT tr = { static_cast<int>(x) + 1, static_cast<int>(y) + 1, static_cast<int>(x) + w + 1, static_cast<int>(y) + S(20) + 1 };
    DrawTxt(dc, g_fontSmall, RGB(0, 0, 0), text, tr, DT_SINGLELINE | DT_VCENTER | DT_CENTER); // faint shadow
    tr = { static_cast<int>(x), static_cast<int>(y), static_cast<int>(x) + w, static_cast<int>(y) + S(20) };
    DrawTxt(dc, g_fontSmall, RGB(255, 255, 255), text, tr, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
}

void DrawStatusIcon(G::Graphics& g, int kind, float x, float y, float s)
{
    if (kind == 1) { // green round tick
        Orb(g, x, y, s);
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
    G::LinearGradientBrush bg(G::PointF(0, 0), G::PointF(0, static_cast<float>(cr.bottom) + 0.01f), A(255, 252, 254, 255), A(255, 232, 243, 251));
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
            Glass(g, x, y, w, h, h / 2, A(255, 112, 214, 242), A(255, 24, 150, 206), A(255, 18, 120, 172), 130);
            G::Pen line(A(120, 120, 180, 214), 1.0f);
            G::LinearGradientBrush fade(G::PointF(x + w, y + h / 2), G::PointF(x + w + S(600), y + h / 2), A(150, 130, 190, 222), A(0, 130, 190, 222));
            G::Pen fadePen(&fade, 1.5f);
            g.DrawLine(&fadePen, x + w + S(8), y + h / 2, x + w + S(600), y + h / 2);
            g.Flush(G::FlushIntentionSync);
            RECT sh = { card.left + 1, card.top + 1, card.right + 1, card.bottom + 1 };
            DrawTxt(m.dc, g_fontBold, RGB(10, 70, 110), it.text, sh, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
            DrawTxt(m.dc, g_fontBold, RGB(255, 255, 255), it.text, card, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
            continue;
        }
        if (it.type == 2) {
            g.Flush(G::FlushIntentionSync);
            DrawTxt(m.dc, g_font, RGB(92, 115, 136), it.text, card, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
            continue;
        }

        const Row& r = g_rows[static_cast<size_t>(it.row)];
        const bool dirty = r.Dirty();
        {   // soft shadow, card, rim, accent
            G::GraphicsPath sp;
            RoundPath(sp, x + 1, y + 2, w, h, static_cast<float>(S(10)));
            G::SolidBrush shb(A(26, 30, 80, 130));
            g.FillPath(&shb, &sp);
            G::GraphicsPath cp;
            RoundPath(cp, x, y, w, h, static_cast<float>(S(10)));
            G::LinearGradientBrush cb(G::PointF(x, y), G::PointF(x, y + h + 0.01f), A(255, 255, 255, 255), A(255, 247, 251, 254));
            g.FillPath(&cb, &cp);
            G::Pen rim(dirty ? A(255, 240, 170, 70) : A(255, 198, 220, 236), 1.0f);
            g.DrawPath(&rim, &cp);
            if (dirty) {
                G::GraphicsPath ap;
                RoundPath(ap, x + 1, y + h * 0.18f, 4, h * 0.64f, 2);
                G::SolidBrush ab(A(255, 244, 160, 40));
                g.FillPath(&ab, &ap);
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
                    static_cast<float>(cb.bottom - cb.top), static_cast<float>(S(9)));
                G::SolidBrush fb(bad ? A(255, 255, 232, 232) : warn ? A(255, 255, 246, 220) : A(255, 255, 255, 255));
                g.FillPath(&fb, &fp);
                G::Pen inner(A(40, 40, 90, 140), 1.0f); // faint inset shadow along the top
                g.DrawLine(&inner, static_cast<float>(cb.left + S(8)), static_cast<float>(cb.top + 1), static_cast<float>(cb.right - S(8)), static_cast<float>(cb.top + 1));
                G::Pen rim(bad ? A(255, 214, 80, 80) : warn ? A(255, 232, 160, 40) : A(255, 150, 190, 220), 1.2f);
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
    MemDC m(dc, W, H);
    PaintBackdrop(m.dc, W, H);
    G::Graphics g(m.dc);
    SmoothAA(g);
    g.SetTextRenderingHint(G::TextRenderingHintClearTypeGridFit);

    // header band
    {
        G::LinearGradientBrush hb(G::PointF(0, 0), G::PointF(0, static_cast<float>(g_hdrH) + 0.01f), A(255, 96, 188, 240), A(255, 22, 120, 198));
        g.FillRectangle(&hb, 0, 0, W, g_hdrH);
        G::LinearGradientBrush gl(G::PointF(0, 0), G::PointF(0, g_hdrH * 0.55f), A(140, 255, 255, 255), A(20, 255, 255, 255));
        g.FillRectangle(&gl, 0, 0, W, static_cast<int>(g_hdrH * 0.5f));
        G::Pen edge(A(255, 12, 86, 146), 1.0f);
        g.DrawLine(&edge, 0, g_hdrH - 1, W, g_hdrH - 1);
        G::Pen hi(A(150, 255, 255, 255), 1.0f);
        g.DrawLine(&hi, 0, g_hdrH, W, g_hdrH);
        Orb(g, static_cast<float>(S(18)), static_cast<float>((g_hdrH - S(46)) / 2), static_cast<float>(S(46)));
        G::FontFamily ff(L"Segoe UI");
        G::Font tf(&ff, static_cast<float>(S(24)), G::FontStyleBold, G::UnitPixel);
        G::Font sf(&ff, static_cast<float>(S(13)), G::FontStyleRegular, G::UnitPixel);
        G::SolidBrush shadow(A(110, 6, 50, 90)), white(A(255, 255, 255, 255)), soft(A(225, 255, 255, 255));
        g.DrawString(L"MW32011NCP", -1, &tf, G::PointF(static_cast<float>(S(76)) + 1, static_cast<float>(S(9)) + 1), &shadow);
        g.DrawString(L"MW32011NCP", -1, &tf, G::PointF(static_cast<float>(S(76)), static_cast<float>(S(9))), &white);
        g.DrawString(L"Configurator  \u2022  Native Community Patches for Call of Duty: Modern Warfare 3", -1, &sf,
            G::PointF(static_cast<float>(S(78)), static_cast<float>(S(41))), &soft);
        const int d = DirtyCount();
        const std::string pill = d ? std::to_string(d) + " unsaved change" + (d == 1 ? "" : "s") : "All changes saved";
        const int pw = TextW(g_fontKey, pill) + S(34), ph = S(28);
        const float px = static_cast<float>(W - S(20) - pw), py = static_cast<float>((g_hdrH - ph) / 2);
        if (d) Glass(g, px, py, static_cast<float>(pw), static_cast<float>(ph), ph / 2.0f, A(255, 255, 202, 110), A(255, 236, 128, 20), A(255, 190, 92, 8), 130);
        else Glass(g, px, py, static_cast<float>(pw), static_cast<float>(ph), ph / 2.0f, A(255, 164, 230, 116), A(255, 64, 164, 40), A(255, 40, 120, 24), 130);
        g.Flush(G::FlushIntentionSync);
        RECT pr = { static_cast<int>(px), static_cast<int>(py), static_cast<int>(px) + pw, static_cast<int>(py) + ph };
        RECT ps = pr;
        OffsetRect(&ps, 1, 1);
        DrawTxt(m.dc, g_fontKey, d ? RGB(120, 60, 0) : RGB(20, 80, 10), pill, ps, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
        DrawTxt(m.dc, g_fontKey, RGB(255, 255, 255), pill, pr, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
    }

    // search pill with a magnifier
    {
        const float x = static_cast<float>(g_searchRc.left), y = static_cast<float>(g_searchRc.top);
        const float w = static_cast<float>(g_searchRc.right - g_searchRc.left), h = static_cast<float>(g_searchRc.bottom - g_searchRc.top);
        G::GraphicsPath p;
        RoundPath(p, x, y, w, h, h / 2);
        G::SolidBrush fb(A(255, 252, 254, 255));
        g.FillPath(&fb, &p);
        G::Pen inner(A(40, 40, 90, 140), 1.0f);
        g.DrawLine(&inner, x + h / 2, y + 1, x + w - h / 2, y + 1);
        G::Pen rim(A(255, 126, 176, 212), 1.2f);
        g.DrawPath(&rim, &p);
        G::Pen mag(A(255, 66, 128, 176), 1.8f);
        mag.SetEndCap(G::LineCapRound);
        const float cx = x + h * 0.52f, cy = y + h * 0.46f, r = h * 0.17f;
        g.DrawEllipse(&mag, cx - r, cy - r, r * 2, r * 2);
        g.DrawLine(&mag, cx + r * 0.72f, cy + r * 0.72f, cx + r * 1.7f, cy + r * 1.7f);
    }
    // panel frames around the navigation and the settings page
    for (const RECT* pr : { &g_navRc, &g_pageRc }) {
        const float x = static_cast<float>(pr->left), y = static_cast<float>(pr->top);
        const float w = static_cast<float>(pr->right - pr->left), h = static_cast<float>(pr->bottom - pr->top);
        G::GraphicsPath sp;
        RoundPath(sp, x - 1, y + 1, w + 2, h + 4, static_cast<float>(S(12)));
        G::SolidBrush sb(A(34, 20, 70, 120));
        g.FillPath(&sb, &sp);
        G::GraphicsPath op;
        RoundPath(op, x - 2, y - 2, w + 4, h + 4, static_cast<float>(S(12)));
        G::Pen white(A(190, 255, 255, 255), 1.5f);
        g.DrawPath(&white, &op);
        G::GraphicsPath ip;
        RoundPath(ip, x - 1, y - 1, w + 2, h + 2, static_cast<float>(S(11)));
        G::Pen rim(A(255, 112, 168, 208), 1.2f);
        g.DrawPath(&rim, &ip);
    }
    g.Flush(G::FlushIntentionSync);
    DrawTxt(m.dc, g_font, RGB(31, 59, 87), g_statusText, g_statusRc, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    BitBlt(dc, 0, 0, W, H, m.dc, 0, 0, SRCCOPY);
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
        G::Graphics g(m.dc);
        if (inPage) {
            G::SolidBrush wb(A(255, 255, 255, 255));
            g.FillRectangle(&wb, 0, 0, w, h);
        } else {
            POINT p = { rc.left, rc.top };
            MapWindowPoints(b, g_main, &p, 1);
            RECT mc;
            GetClientRect(g_main, &mc);
            PaintBackdrop(m.dc, mc.right, mc.bottom, p.x, p.y);
        }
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
        const float s = static_cast<float>(S(20)), x = 2.0f, y = (h - s) / 2.0f;
        if (focus) {
            G::GraphicsPath ring;
            RoundPath(ring, x - 2, y - 2, s + 4, s + 4, static_cast<float>(S(7)));
            G::Pen rp(A(150, 60, 160, 235), 2.0f);
            g.DrawPath(&rp, &ring);
        }
        if (checked) Glass(g, x, y, s, s, static_cast<float>(S(6)), A(255, down ? 120 : 164, 230, 116), A(255, 56, 158, 36), A(255, 34, 118, 22), 140);
        else Glass(g, x, y, s, s, static_cast<float>(S(6)), A(255, 255, 255, 255), A(255, hot ? 196 : 214, hot ? 224 : 232, 246),
                   hot ? A(255, 60, 140, 206) : A(255, 120, 170, 206), 100);
        if (checked) {
            G::Pen sh(A(90, 10, 70, 10), std::max(2.0f, s / 6.0f));
            G::Pen pen(A(255, 255, 255, 255), std::max(2.0f, s / 6.5f));
            for (G::Pen* p : { &sh, &pen }) {
                p->SetStartCap(G::LineCapRound);
                p->SetEndCap(G::LineCapRound);
                p->SetLineJoin(G::LineJoinRound);
            }
            G::PointF pts[3] = { G::PointF(x + s * 0.24f, y + s * 0.54f), G::PointF(x + s * 0.43f, y + s * 0.73f), G::PointF(x + s * 0.78f, y + s * 0.28f) };
            G::PointF pts2[3] = { G::PointF(pts[0].X, pts[0].Y + 1), G::PointF(pts[1].X, pts[1].Y + 1), G::PointF(pts[2].X, pts[2].Y + 1) };
            g.DrawLines(&sh, pts2, 3);
            g.DrawLines(&pen, pts, 3);
        }
        g.Flush(G::FlushIntentionSync);
        RECT tr = { static_cast<int>(x + s) + S(10), 0, w, h };
        const bool inPageKey = inPage && id >= ID_CTL_BASE && id < ID_HELP_BASE;
        DrawTxt(m.dc, inPageKey ? g_fontKey : g_font, dis ? RGB(130, 150, 168) : RGB(31, 59, 87), text, tr, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    } else {
        const bool green = id == ID_SAVE;
        G::Color top, bot, rim;
        if (dis) { top = A(255, 226, 236, 244); bot = A(255, 196, 210, 224); rim = A(255, 168, 186, 204); }
        else if (green) {
            top = A(255, down ? 110 : hot ? 188 : 160, down ? 196 : hot ? 240 : 228, down ? 70 : hot ? 130 : 108);
            bot = A(255, down ? 36 : 56, down ? 128 : hot ? 184 : 164, down ? 20 : 34);
            rim = A(255, 34, 120, 22);
        } else {
            top = A(255, down ? 86 : hot ? 150 : 120, down ? 170 : hot ? 220 : 204, down ? 226 : 248);
            bot = A(255, down ? 20 : 34, down ? 100 : hot ? 156 : 140, down ? 168 : hot ? 226 : 214);
            rim = A(255, 24, 104, 170);
        }
        Glass(g, 1, 1, static_cast<float>(w - 2), static_cast<float>(h - 3), static_cast<float>(h) / 2.2f, top, bot, rim, dis ? 80 : (down ? 60 : 140));
        if (focus && !dis) {
            G::GraphicsPath ring;
            RoundPath(ring, 3, 3, static_cast<float>(w - 6), static_cast<float>(h - 7), static_cast<float>(h) / 2.4f);
            G::Pen rp(A(170, 255, 255, 255), 1.2f);
            rp.SetDashStyle(G::DashStyleDot);
            g.DrawPath(&rp, &ring);
        }
        g.Flush(G::FlushIntentionSync);
        RECT tr = { 0, down ? 1 : 0, w, h - 2 + (down ? 1 : 0) };
        if (!dis) {
            RECT sr = tr;
            OffsetRect(&sr, 0, 1);
            DrawTxt(m.dc, g_fontKey, green ? RGB(20, 80, 10) : RGB(8, 60, 110), text, sr, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
        }
        DrawTxt(m.dc, g_fontKey, dis ? RGB(132, 152, 170) : RGB(255, 255, 255), text, tr, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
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

void RoundRegion(HWND h, int radius)
{
    RECT rc;
    GetWindowRect(h, &rc);
    SetWindowRgn(h, CreateRoundRectRgn(0, 0, rc.right - rc.left + 1, rc.bottom - rc.top + 1, radius * 2, radius * 2), TRUE);
}

void Layout()
{
    RECT rc;
    GetClientRect(g_main, &rc);
    const int pad = S(16), navW = S(184), bottomBar = S(60);
    g_hdrH = S(70);
    const int toolY = g_hdrH + S(14), toolH = S(34);
    const int top = toolY + toolH + S(14);
    const int panelH = rc.bottom - top - bottomBar;

    g_searchRc = { pad, toolY, pad + navW + S(170), toolY + toolH };
    const int editH = FontH(g_font);
    MoveWindow(g_search, g_searchRc.left + S(40), toolY + (toolH - editH) / 2, g_searchRc.right - g_searchRc.left - S(40) - S(16), editH, TRUE);
    MoveWindow(g_chkDev, g_searchRc.right + S(18), toolY + S(4), S(240), S(26), TRUE);

    g_navRc = { pad, top, pad + navW, top + panelH };
    g_pageRc = { pad + navW + S(16), top, rc.right - pad, top + panelH };
    MoveWindow(g_nav, g_navRc.left, g_navRc.top, navW, panelH, TRUE);
    MoveWindow(g_page, g_pageRc.left, g_pageRc.top, g_pageRc.right - g_pageRc.left, panelH, TRUE);
    RoundRegion(g_nav, S(11));
    RoundRegion(g_page, S(11));

    const int bh = S(34), by = rc.bottom - bottomBar + (bottomBar - bh) / 2;
    MoveWindow(g_btnSave, pad, by, S(110), bh, TRUE);
    MoveWindow(g_btnRevert, pad + S(120), by, S(110), bh, TRUE);
    MoveWindow(g_chkLive, pad + S(246), by + S(4), S(210), S(26), TRUE);
    const int right1 = rc.right - pad - S(136), right2 = right1 - S(10) - S(150);
    MoveWindow(g_btnLog, right1, by, S(136), bh, TRUE);
    MoveWindow(g_btnFolder, right2, by, S(150), bh, TRUE);
    g_statusRc = { pad + S(470), by, right2 - S(14), by + bh };
    if (g_statusRc.right < g_statusRc.left + S(60)) g_statusRc.right = g_statusRc.left + S(60);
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
    G::Graphics g(m.dc);
    SmoothAA(g);
    G::SolidBrush bg(A(255, 244, 250, 254));
    g.FillRectangle(&bg, 0, 0, w, h);
    const bool sel = (d->itemState & ODS_SELECTED) != 0, hot = static_cast<int>(d->itemID) == g_navHot;
    if (sel) Glass(g, static_cast<float>(S(7)), static_cast<float>(S(3)), static_cast<float>(w - S(14)), static_cast<float>(h - S(6)), static_cast<float>(S(10)),
                   A(255, 128, 210, 248), A(255, 36, 140, 214), A(255, 26, 108, 176), 130);
    else if (hot) Glass(g, static_cast<float>(S(7)), static_cast<float>(S(3)), static_cast<float>(w - S(14)), static_cast<float>(h - S(6)), static_cast<float>(S(10)),
                        A(255, 232, 245, 254), A(255, 204, 232, 250), A(255, 150, 200, 232), 70);
    if (SectionDirty(t)) {
        G::SolidBrush dot(A(255, 242, 150, 30));
        g.FillEllipse(&dot, static_cast<float>(w - S(26)), static_cast<float>(h / 2 - S(4)), static_cast<float>(S(8)), static_cast<float>(S(8)));
    }
    g.Flush(G::FlushIntentionSync);
    RECT tr = { S(22), 0, w - S(30), h };
    if (sel) {
        RECT sr = tr;
        OffsetRect(&sr, 1, 1);
        DrawTxt(m.dc, g_fontKey, RGB(8, 60, 110), t, sr, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    }
    DrawTxt(m.dc, sel ? g_fontKey : g_font, sel ? RGB(255, 255, 255) : RGB(31, 59, 87), t, tr, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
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
        g_brPanel = CreateSolidBrush(RGB(244, 250, 254));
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
        g_chkLive = Child("BUTTON", "Apply changes instantly", BS_AUTOCHECKBOX | WS_TABSTOP, ID_LIVE);
        g_btnFolder = Child("BUTTON", "Open game folder", BS_PUSHBUTTON | WS_TABSTOP, ID_FOLDER);
        g_btnLog = Child("BUTTON", "Open mod log", BS_PUSHBUTTON | WS_TABSTOP, ID_LOG);
        RebuildNav();

        g_icon = MakeOrbIcon(32);
        SendMessageA(h, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(g_icon));
        SendMessageA(h, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(MakeOrbIcon(16)));
        const COLORREF cap = RGB(150, 208, 244), txt = RGB(18, 52, 86), brd = RGB(110, 165, 205);
        DwmSetWindowAttribute(h, 35 /*DWMWA_CAPTION_COLOR*/, &cap, sizeof(cap));
        DwmSetWindowAttribute(h, 36 /*DWMWA_TEXT_COLOR*/, &txt, sizeof(txt));
        DwmSetWindowAttribute(h, 34 /*DWMWA_BORDER_COLOR*/, &brd, sizeof(brd));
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
        SetBkColor(dc, RGB(252, 254, 255));
        SetTextColor(dc, RGB(31, 59, 87));
        static HBRUSH br = CreateSolidBrush(RGB(252, 254, 255));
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
        case ID_SAVE: SaveAll(); break;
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
