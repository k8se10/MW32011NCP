// NCP's settings in the game's own Options, on the main screen and in the pause menu: an entry "NCP SETTINGS" in the list of
// every Options page, behind it a page with its own list of topics. native_settings_menu.h makes them out of the game's own
// menu parts (tested on the real menu files by tools/native_settings_test), native_settings_topics.h reads the settings file.
//
// The game draws, focuses and plays the sounds. A row asks for a change through a console variable (ncp_menu_ask), which is
// read here once a frame. A change is written to the settings file a moment later, and the mod's hot reload picks it up from
// there, exactly as if the file had been edited by hand.
#include "native_settings_x64.h"

#include <windows.h>
#include <cstdio>
#include <map>

#include "game_exe_detect.h"
#include "mod_config.h"
#include "native_settings_menu.h"
#include "native_settings_topics.h"
#include "signature_scan.h"

void LogFromController(const char* msg);
extern "C" const char* GetDvarStringX64_Exported(const char* name);
extern "C" void* FindDvarX64_Exported(const char* name);

namespace {

using native_menu::Menu;
using settings_model::Row;

// The engine's list of its menus: +0x38 which, +0x1438 how many (640 at most).
constexpr const char* kMenusSignature =
    "48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 8B E9 41 8B F8 48 8D 0D ?? ?? ?? ?? 8B F2 E8 ?? ?? ?? ?? 85 C0 0F 84 ?? ?? ?? ?? "
    "E8 ?? ?? ?? ?? 84 C0 0F 84 ?? ?? ?? ?? E8 ?? ?? ?? ??";
constexpr int kMostMenus = 640;
constexpr const char* kAsk = "ncp_menu_ask";
constexpr DWORD kWriteAfterMs = 350;

unsigned char* g_menus = nullptr;
bool g_looked = false, g_off = false;

int& MenuCount() { return *reinterpret_cast<int*>(g_menus + 0x1438); }
Menu** MenuList() { return reinterpret_cast<Menu**>(g_menus + 0x38); }
Menu* Known(const std::string& name)
{
    const int n = MenuCount();
    for (int i = 0; i < n && i < kMostMenus; ++i) {
        Menu* m = MenuList()[i];
        if (m && m->window.name && name == m->window.name) return m;
    }
    return nullptr;
}

// One set of Options pages: the main screen's, or the pause menu's ("_ingame").
struct Pages
{
    explicit Pages(const char* e) : end(e) {}
    const char* end;
    // Never freed. When a level brings its own version of a menu, the engine sets the version before it aside, with our rows in
    // it, and goes through it again whenever a level is unloaded (a crash in that walk, 2026-12-27: rows freed two builds later).
    // A build happens about once per level.
    native_menu::Arena* arena = nullptr;
    native_menu::SettingsPage* page = nullptr;
    native_menu::Entered entered[5];
    std::vector<native_settings::Topic> topics;
    bool open = false, failed = false;
    int topic = -1, row = -2;
    unsigned asks[native_menu::kRows][2] = {};
};
constexpr const char* kOptions[5] = { "pc_options_video", "pc_options_audio", "pc_options_controls", "pc_options_voice", "pc_options_chat" };
Pages g_pages[2] = { Pages(""), Pages("_ingame") };

std::vector<Row> g_rows;
std::map<int, bool> g_changed; // rows to write
DWORD g_changedAt = 0;
unsigned g_number = 0;
std::string g_lastAsk;

bool ReadSettings(std::vector<Row>& rows)
{
    char path[MAX_PATH];
    GetActiveConfigPath(path, sizeof(path));
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    const DWORD size = GetFileSize(f, nullptr);
    if (size == 0 || size > 4u << 20) { CloseHandle(f); return false; }
    std::string data(size, '\0');
    DWORD got = 0;
    const BOOL ok = ReadFile(f, &data[0], size, &got, nullptr);
    CloseHandle(f);
    if (!ok) return false;
    data.resize(got);
    std::vector<std::string> sections;
    rows.clear();
    settings_model::ParseIni(data, rows, sections);
    settings_model::Enrich(rows);
    return !rows.empty();
}

bool SameKeys(const std::vector<Row>& a, const std::vector<Row>& b)
{
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) if (a[i].key != b[i].key || a[i].section != b[i].section) return false;
    return true;
}

void WriteChanges()
{
    if (g_changed.empty()) return;
    char path[MAX_PATH];
    GetActiveConfigPath(path, sizeof(path));
    for (const auto& c : g_changed) {
        const Row& r = g_rows[c.first];
        const BOOL ok = WritePrivateProfileStringA(r.section.c_str(), r.key.c_str(), r.cur.c_str(), path);
        char line[256];
        sprintf_s(line, "[native-settings] [%.40s] %.60s=%.60s%s", r.section.c_str(), r.key.c_str(), r.cur.c_str(), ok ? "" : " (the settings file could not be written)");
        LogFromController(line);
    }
    g_changed.clear();
}

bool In(const Pages& p)
{
    if (!p.page || !p.page->menu || Known(std::string("ncp_settings") + p.end) != p.page->menu) return false;
    const Menu* m = Known(std::string(kOptions[0]) + p.end);
    return m && m == p.entered[0].menu && m->items == p.entered[0].ours;
}

void Put(Pages& p)
{
    const std::string end = p.end;
    Menu* video = Known(kOptions[0] + end);
    if (!video || !video->items || p.failed) return; // these menus are not there now
    if (g_rows.empty() && !ReadSettings(g_rows)) return;

    p.arena = new native_menu::Arena;
    p.page = new native_menu::SettingsPage;
    p.topics = native_settings::Topics(g_rows, native_menu::kRows);
    p.open = false;
    p.topic = -1;
    std::vector<std::string> titles;
    for (const auto& t : p.topics) titles.push_back(t.title);
    int entries = 0;
    bool ok = native_menu::Build(*p.arena, video, ("ncp_settings" + end).c_str(), (kOptions[0] + end).c_str(), titles, *p.page);
    if (ok) {
        int at = -1;
        const int n = MenuCount();
        for (int i = 0; i < n; ++i) if (MenuList()[i] && MenuList()[i]->window.name && "ncp_settings" + end == MenuList()[i]->window.name) at = i;
        if (at < 0 && n >= kMostMenus - 1) ok = false;
        else if (at >= 0) MenuList()[at] = p.page->menu;
        else { MenuList()[n] = p.page->menu; MenuCount() = n + 1; }
    }
    if (ok) {
        std::string go = "\"play\" \"mouse_click\" ; ";
        for (const char* o : kOptions) go += "\"close\" \"" + (o + end) + "\" ; ";
        go += "\"open\" \"ncp_settings" + end + "\" ; ";
        for (int i = 0; i < 5; ++i) {
            p.entered[i] = native_menu::Entered{};
            Menu* m = Known(kOptions[i] + end);
            if (m && m->items && native_menu::Enter(*p.arena, m, "NCP SETTINGS", go, p.entered[i])) ++entries;
        }
    }
    p.failed = !ok || !p.entered[0].menu;
    char line[200];
    sprintf_s(line, p.failed ? "[native-settings] the Options pages%.10s are not made the way we know: NCP's settings are not in them"
                             : "[native-settings] in the Options%.10s: %d entries, %d topics, %d KB", p.end, entries, static_cast<int>(p.topics.size()), static_cast<int>(p.arena->Bytes() / 1024));
    LogFromController(line);
}

void Ask(Pages& p, int row, int way)
{
    p.asks[row][way] = ++g_number;
    native_menu::Ask(*p.page, row, way, g_number);
}

void ShowTopic(Pages& p, int topic)
{
    p.topic = topic;
    p.row = -2;
    const auto& t = p.topics[topic];
    const int n = static_cast<int>(t.rows.size());
    for (int r = 0; r < n; ++r) {
        const Row& s = g_rows[t.rows[r]];
        p.page->names[r].Say(native_settings::Shorter(native_settings::Caption(s), 32));
        p.page->values[r].Say(native_settings::Value(s));
        Ask(p, r, 0);
        Ask(p, r, 1);
    }
    p.page->title.Say(t.title);
    native_menu::Use(*p.page, n, topic);
}

void Requests(Pages& p)
{
    if (!FindDvarX64_Exported(kAsk)) return;
    const char* s = GetDvarStringX64_Exported(kAsk);
    if (!s || g_lastAsk == s) return;
    g_lastAsk.assign(s, strnlen_s(s, 60));
    char way = 0;
    int row = -1;
    unsigned number = 0;
    if (sscanf_s(g_lastAsk.c_str(), "%c_%d_%u", &way, 1u, &row, &number) != 3 || (way != 'n' && way != 'p')) return;
    if (p.topic < 0 || row < 0 || row >= static_cast<int>(p.topics[p.topic].rows.size()) || number != p.asks[row][way == 'n']) return; // an old one
    const int index = p.topics[p.topic].rows[row];
    Row& r = g_rows[index];
    std::string to;
    Ask(p, row, way == 'n');
    if (!native_settings::Step(r, way == 'n', to)) return;
    r.cur = to;
    p.page->values[row].Say(native_settings::Value(r));
    g_changed[index] = true;
    g_changedAt = GetTickCount();
}

void Live(Pages& p)
{
    const bool open = (p.page->menu->window.flags & native_menu::kVisible) != 0;
    if (open && !p.open) { // what the file says now, it may have been changed elsewhere
        std::vector<Row> rows;
        if (g_changed.empty() && ReadSettings(rows)) {
            const bool same = SameKeys(rows, g_rows);
            if (same) g_rows = std::move(rows);
        }
        p.topic = -1;
    }
    p.open = open;
    if (!open) return;

    int topic = -1, row = -1;
    for (int k = 0; k < p.page->topics; ++k) if (p.page->topic[k]->window.flags & native_menu::kFocused) topic = k;
    for (int r = 0; r < native_menu::kRows; ++r) if (p.page->row[r]->window.flags & native_menu::kFocused) row = r;
    if (row < 0 && topic >= 0 && topic != p.topic) ShowTopic(p, topic);
    else if (p.topic < 0) ShowTopic(p, 0);
    if (row != p.row) {
        p.row = row;
        const auto& t = p.topics[p.topic];
        p.page->about.Say(row >= 0 && row < static_cast<int>(t.rows.size()) ? native_settings::About(g_rows[t.rows[row]]) : "");
    }
    Requests(p);
}

void Frame()
{
    if (!g_looked) {
        g_looked = true;
        const SigScan::Result r = SigScan::FindPatternInMainModule(kMenusSignature);
        if (!r.found) { g_off = true; LogFromController("[native-settings] the game's menus were not found: NCP's settings are not in them"); return; }
        g_menus = reinterpret_cast<unsigned char*>(SigScan::ResolveRipRelativeAt(r.address + 0x17, r.address + 0x1B));
        g_number = GetTickCount() & 0xFFFFF;
    }
    static DWORD s_checked = 0;
    const DWORD now = GetTickCount();
    const bool check = now - s_checked > 100;
    if (check) s_checked = now;
    for (Pages& p : g_pages) {
        if (check && !In(p)) Put(p);
        if (p.page && !p.failed && (p.open || check) && In(p)) Live(p);
        else p.open = false;
    }
    if (!g_changed.empty() && now - g_changedAt > kWriteAfterMs) WriteChanges();
}

int Fault(unsigned long code)
{
    char line[120];
    sprintf_s(line, "[native-settings] fault 0x%08lX: switched off until the game is started again", code);
    LogFromController(line);
    return EXCEPTION_EXECUTE_HANDLER;
}

} // namespace

void NativeSettings_FrameX64()
{
    if (g_off || !g_modConfig.nativeSettingsMenu || GetDetectedGameExecutable() != GameExecutable::SP) return;
    __try {
        Frame();
    } __except (Fault(GetExceptionCode())) {
        g_off = true;
    }
}
