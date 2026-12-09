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
#include <shellapi.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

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
    HWND ctl = nullptr;
    bool Dirty() const { return cur != orig; }
};

std::vector<Row> g_rows;
std::string g_iniPath;
std::string g_gameDir;
HWND g_main, g_nav, g_search, g_page, g_btnSave, g_btnRevert, g_btnFolder, g_btnLog, g_chkDev, g_chkLive, g_status;
HFONT g_font, g_fontBold;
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

void UpdateTitle()
{
    const int d = DirtyCount();
    std::string t = "MW32011NCP Configurator";
    if (d) t += "  -  " + std::to_string(d) + " unsaved change" + (d == 1 ? "" : "s");
    SetWindowTextA(g_main, t.c_str());
    EnableWindow(g_btnSave, d > 0);
    EnableWindow(g_btnRevert, d > 0);
}

HWND Make(const char* cls, const char* text, DWORD style, int x, int y, int w, int h, int id, DWORD ex = 0)
{
    HWND c = CreateWindowExA(ex, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, g_page, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        GetModuleHandleA(nullptr), nullptr);
    SendMessageA(c, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    return c;
}

int MeasureHelp(const std::string& text, int width)
{
    HDC dc = GetDC(g_page);
    HFONT old = static_cast<HFONT>(SelectObject(dc, g_font));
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

void BuildPage()
{
    SyncFromControls();
    for (Row& r : g_rows) r.ctl = nullptr;
    for (HWND c = GetWindow(g_page, GW_CHILD); c;) { HWND n = GetWindow(c, GW_HWNDNEXT); DestroyWindow(c); c = n; }

    char filterBuf[128] = {};
    GetWindowTextA(g_search, filterBuf, sizeof(filterBuf));
    const std::string filter = Lower(Trim(filterBuf));
    const std::string section = SelectedSection();
    const bool showDev = SendMessageA(g_chkDev, BM_GETCHECK, 0, 0) == BST_CHECKED;

    RECT rc;
    GetClientRect(g_page, &rc);
    const int pageW = rc.right - GetSystemMetrics(SM_CXVSCROLL);
    const int pad = S(12), labelW = S(290), ctlX = pad + labelW + S(8);
    const int ctlW = std::min(S(260), std::max(S(120), pageW - ctlX - pad));
    int y = S(8);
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
            HWND g = Make("STATIC", r.group.c_str(), SS_LEFT, pad, y + S(6), pageW - 2 * pad, S(20), -1);
            SendMessageA(g, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontBold), TRUE);
            y += S(30);
        }
        lastGroup = r.group;
        const int id = ID_CTL_BASE + static_cast<int>(i);
        std::string label = r.key;
        if (!filter.empty()) label = r.section + " / " + r.key;
        if (r.restart) label += "   (restart)";
        if (r.kind == Kind::Check) {
            r.ctl = Make("BUTTON", label.c_str(), BS_AUTOCHECKBOX | WS_TABSTOP, pad, y, pageW - 2 * pad, S(22), id);
            SendMessageA(r.ctl, BM_SETCHECK, r.cur == "1" ? BST_CHECKED : BST_UNCHECKED, 0);
        } else {
            Make("STATIC", label.c_str(), SS_LEFT | SS_CENTERIMAGE, pad, y, labelW, S(24), -1);
            if (r.kind == Kind::Combo) {
                r.ctl = Make("COMBOBOX", "", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, ctlX, y, ctlW, S(200), id);
                int sel = -1;
                for (size_t k = 0; k < r.opts.size(); ++k) {
                    std::string t = r.opts[k].first + " = " + r.opts[k].second;
                    SendMessageA(r.ctl, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(t.c_str()));
                    if (r.opts[k].first == r.cur) sel = static_cast<int>(k);
                }
                SendMessageA(r.ctl, CB_SETCURSEL, static_cast<WPARAM>(sel), 0);
            } else {
                r.ctl = Make("EDIT", r.cur.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, ctlX, y, ctlW, S(24), id, WS_EX_CLIENTEDGE);
            }
        }
        y += S(26);
        if (!r.help.empty()) {
            const int hh = MeasureHelp(r.help, pageW - 2 * pad - S(18));
            Make("STATIC", r.help.c_str(), SS_LEFT | SS_NOPREFIX, pad + S(18), y, pageW - 2 * pad - S(18), hh, ID_HELP_BASE + static_cast<int>(i));
            y += hh;
        }
        y += S(12);
    }
    if (shown == 0) Make("STATIC", filter.empty() ? "Nothing in this section." : "No settings match.", SS_LEFT, pad, S(12), S(400), S(20), -1);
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
    ScrollWindow(g_page, 0, delta, nullptr, nullptr);
    UpdateWindow(g_page);
}

int CurrentScroll()
{
    SCROLLINFO si = { sizeof(si), SIF_POS };
    GetScrollInfo(g_page, SB_VERT, &si);
    return si.nPos;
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
    int failed = 0;
    for (Row& r : g_rows) if (r.Dirty() && !WriteRow(r)) ++failed;
    if (failed) {
        MessageBoxA(g_main, "Could not write the config file. Check that it is not read-only and that the game folder is writable.",
            "MW32011NCP Configurator", MB_ICONERROR);
    }
    UpdateTitle();
    SetWindowTextA(g_status, failed ? "Save failed." : "Saved. A running game applies most changes within about a second.");
    return failed == 0;
}

void Revert()
{
    for (Row& r : g_rows) { r.cur = r.orig; r.ctl = nullptr; } // no control: BuildPage must not read the old values back
    BuildPage();
    SetWindowTextA(g_status, "Reverted to the last saved values.");
}

void CommitOne(int idx)
{
    if (idx < 0 || idx >= static_cast<int>(g_rows.size())) return;
    Row& r = g_rows[static_cast<size_t>(idx)];
    r.cur = ReadControl(r);
    if (SendMessageA(g_chkLive, BM_GETCHECK, 0, 0) == BST_CHECKED && r.Dirty()) {
        if (WriteRow(r)) SetWindowTextA(g_status, ("Applied " + r.key + " = " + r.cur).c_str());
        else SetWindowTextA(g_status, "Could not write the config file.");
    }
    UpdateTitle();
}

void OpenPath(const std::string& p, const char* verb = "open")
{
    ShellExecuteA(g_main, verb, p.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// ---- Window procedures ------------------------------------------------------------------------------

LRESULT CALLBACK PageProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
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
    case WM_CTLCOLORSTATIC: {
        const int id = GetDlgCtrlID(reinterpret_cast<HWND>(l));
        HDC dc = reinterpret_cast<HDC>(w);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, id >= ID_HELP_BASE ? RGB(100, 100, 100) : GetSysColor(COLOR_WINDOWTEXT));
        return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
    }
    case WM_CTLCOLORBTN:
        return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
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
    const int pad = S(10), navW = S(170), top = S(40), bottom = S(44);
    MoveWindow(g_search, pad, S(8), navW + S(150), S(24), TRUE);
    MoveWindow(g_chkDev, pad + navW + S(170), S(8), S(210), S(24), TRUE);
    MoveWindow(g_nav, pad, top, navW, rc.bottom - top - bottom, TRUE);
    MoveWindow(g_page, pad + navW + pad, top, rc.right - navW - 3 * pad, rc.bottom - top - bottom, TRUE);
    const int by = rc.bottom - bottom + S(8), bh = S(28);
    MoveWindow(g_btnSave, pad, by, S(90), bh, TRUE);
    MoveWindow(g_btnRevert, pad + S(98), by, S(90), bh, TRUE);
    MoveWindow(g_chkLive, pad + S(200), by, S(170), bh, TRUE);
    MoveWindow(g_status, pad + S(380), by, std::max(S(100), static_cast<int>(rc.right) - 2 * pad - S(380) - S(250)), bh, TRUE);
    MoveWindow(g_btnFolder, rc.right - pad - S(240), by, S(116), bh, TRUE);
    MoveWindow(g_btnLog, rc.right - pad - S(116), by, S(116), bh, TRUE);
    if (!g_rows.empty()) BuildPage();
}

HWND Child(const char* cls, const char* text, DWORD style, int id, DWORD ex = 0)
{
    HWND c = CreateWindowExA(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_main, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        GetModuleHandleA(nullptr), nullptr);
    SendMessageA(c, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    return c;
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
        strcpy_s(lf.lfFaceName, "Segoe UI");
        g_font = CreateFontIndirectA(&lf);
        lf.lfWeight = FW_SEMIBOLD;
        lf.lfHeight = -MulDiv(10, g_dpi, 72);
        g_fontBold = CreateFontIndirectA(&lf);

        g_search = Child("EDIT", "", ES_AUTOHSCROLL | WS_TABSTOP, ID_SEARCH, WS_EX_CLIENTEDGE);
        SendMessageA(g_search, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Search all settings..."));
        g_chkDev = Child("BUTTON", "Show developer settings", BS_AUTOCHECKBOX | WS_TABSTOP, ID_DEV);
        g_nav = Child("LISTBOX", "", LBS_NOTIFY | WS_VSCROLL | WS_TABSTOP, ID_NAV, WS_EX_CLIENTEDGE);
        g_page = CreateWindowExA(WS_EX_CLIENTEDGE, "NcpPage", "", WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_CLIPCHILDREN, 0, 0, 10, 10, h, nullptr,
            GetModuleHandleA(nullptr), nullptr);
        g_btnSave = Child("BUTTON", "Save", BS_PUSHBUTTON | WS_TABSTOP, ID_SAVE);
        g_btnRevert = Child("BUTTON", "Revert", BS_PUSHBUTTON | WS_TABSTOP, ID_REVERT);
        g_chkLive = Child("BUTTON", "Apply changes instantly", BS_AUTOCHECKBOX | WS_TABSTOP, ID_LIVE);
        g_status = Child("STATIC", "", SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS, -1);
        g_btnFolder = Child("BUTTON", "Open game folder", BS_PUSHBUTTON | WS_TABSTOP, ID_FOLDER);
        g_btnLog = Child("BUTTON", "Open mod log", BS_PUSHBUTTON | WS_TABSTOP, ID_LOG);
        RebuildNav();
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
        mm->ptMinTrackSize = { S(760), S(420) };
        return 0;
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

    // Developer check: "--dump <file>" writes how every key was classified, then exits.
    if (const char* d = strstr(cmd ? cmd : "", "--dump ")) {
        FILE* f = nullptr;
        if (fopen_s(&f, d + 7, "w") == 0 && f) {
            for (const Row& r : g_rows) {
                fprintf(f, "%s/%s = %s  [%s]", r.section.c_str(), r.key.c_str(), r.cur.c_str(),
                    r.kind == Kind::Check ? "check" : r.kind == Kind::Combo ? "combo" : "edit");
                for (auto& o : r.opts) fprintf(f, " {%s=%s}", o.first.c_str(), o.second.c_str());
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
    wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    wc.lpszClassName = "NcpPage";
    RegisterClassA(&wc);
    wc.lpfnWndProc = MainProc;
    wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    wc.lpszClassName = "NcpConfigurator";
    wc.hIcon = LoadIcon(nullptr, IDI_APPLICATION);
    RegisterClassA(&wc);

    HWND h = CreateWindowExA(0, "NcpConfigurator", "MW32011NCP Configurator", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
        1000, 720, nullptr, nullptr, inst, nullptr);
    if (!h) return 1;
    ShowWindow(h, show);
    BuildPage();
    SetWindowTextA(g_status, g_iniPath.c_str());

    MSG msg;
    while (GetMessageA(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageA(g_main, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }
    return 0;
}
