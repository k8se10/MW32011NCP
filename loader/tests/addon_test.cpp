// Offline test of signed add-ons: packages made by tools/package_addon.ps1 go through the updater's real offer, signature
// check, unpack and install, then through the loader's real plugin loading. Only the network and the in-game notice are
// stand-ins. Run by loader/tests/run_addon_test.bat (needs the signing key, so on the maintainer's PC only).
#define NCP_UPDATER_OFFLINE_TEST
static const char* g_version = "0.0.7-x64";
#define NCP_UPDATER_CURRENT_VERSION g_version
#include "../src/update_checker.cpp"
#include <cstdarg>
#include "MinHook.h"
#include <map>

namespace ncp_loader {
static std::string g_dir, g_log;
CoreExports g_core = {};
const char* GameDir() { return g_dir.c_str(); }
void* FindGameWindow() { return reinterpret_cast<void*>(1); }
void Log(const char* fmt, ...) { char b[2048]; va_list a; va_start(a, fmt); vsnprintf(b, sizeof(b), fmt, a); va_end(a); g_log += b; g_log += "\n"; }

namespace {
std::map<std::string, std::string> g_web;   // address -> text
std::map<std::string, std::string> g_files; // address -> local file
std::string Narrow(const std::wstring& w) { std::string s; for (wchar_t c : w) s += static_cast<char>(c); return s; }
bool HttpGetString(const std::wstring& url, std::string& out, size_t) { auto i = g_web.find(Narrow(url)); if (i == g_web.end()) return false; out = i->second; return true; }
bool Download(const std::string& url, uint64_t, const std::string&, const std::string& dest, const char*) { auto i = g_files.find(url); return i != g_files.end() && CopyFileA(i->second.c_str(), dest.c_str(), FALSE); }

int g_answer = 1, g_asked = 0, g_failed = 0;
std::string g_modal;
std::string g_noTo; // a question with this in it is answered with no
// The notice as the mod really does it (proxy_d3d9/src/overlay_hud.cpp): one window to a tag, a second one is not shown while the first is up; a busy one stays whatever is pressed. The player answers questions with g_answer and
// closes everything else with A, which is a choice, too, and waits to be taken.
bool g_up = false; unsigned g_upFlags = 0; int g_choice = 0;
void Press() { if (!g_up || (g_upFlags & kFlagBusy)) return; g_choice = !(g_upFlags & kFlagCancelable) ? 1 : !g_noTo.empty() && g_modal.find(g_noTo) != std::string::npos ? 2 : g_answer; g_up = false; }
void Show(int, const char* t, unsigned f) { if (g_up) return; g_up = true; g_upFlags = f; g_modal = t; if (f == kFlagCancelable) ++g_asked; }
int Update(int, const char* t, unsigned f) { if (!g_up) return 0; if (f == kFlagCancelable && g_upFlags != f) ++g_asked; g_upFlags = f; g_modal = t; return 1; }
int Take(int) { if (!g_choice) Press(); const int c = g_choice; g_choice = 0; return c; }
int Shown(int) { Press(); return g_up; }

} // namespace
const MW3NCP_PluginAPI* g_api_for_test();
void TerminateHooksForTest();
namespace {
void Check(bool ok, const char* what) { printf("%s  %s\n", ok ? "ok  " : "FAIL", what); if (!ok) { ++g_failed; printf("%s", g_log.c_str()); } g_log.clear(); }
std::string Read(const std::string& p) { std::string s; FILE* f = nullptr; if (!fopen_s(&f, p.c_str(), "rb") && f) { char b[4096]; size_t n; while ((n = fread(b, 1, sizeof(b), f)) > 0) s.append(b, n); fclose(f); } return s; }
void Write(const std::string& p, const std::string& s) { FILE* f = nullptr; if (!fopen_s(&f, p.c_str(), "wb") && f) { fwrite(s.data(), 1, s.size(), f); fclose(f); } }
long Size(const std::string& p) { return static_cast<long>(Read(p).size()); }

// Puts <tag>.zip and .sig "on GitHub", from files in the package folder.
void Publish(const std::string& tag, const std::string& zip, const std::string& sig)
{
    const std::string base = std::string(kTrustedDownloadPrefix) + tag + "/" + tag + ".zip", sha(64, 'a');
    g_files[base] = zip; g_files[base + ".sig"] = sig;
    g_web[std::string(kReleaseByTagApi) + tag] = "{\"assets\":[{\"name\":\"" + tag + ".zip\",\"size\":" + std::to_string(Size(zip)) + ",\"digest\":\"sha256:" + sha + "\",\"browser_download_url\":\"" + base +
        "\"},{\"name\":\"" + tag + ".zip.sig\",\"size\":64,\"digest\":\"sha256:" + sha + "\",\"browser_download_url\":\"" + base + ".sig\"}]}";
}
void List(const std::string& entries) { g_web[Narrow(kAddonsUrl)] = "{\"schema\":1,\"addons\":[" + entries + "]}"; }
void Run(int answer) { g_answer = answer; g_asked = 0; g_modal.clear(); g_up = false; g_choice = 0; g_shownFlags = 0; Version v{}; ParseVersion(NCP_UPDATER_CURRENT_VERSION, v, true); g_modalTag = kAddonModalTag; g_installed.clear(); g_levelsToBuild = false; g_restarts = 0; CheckForAddons(v); FinishAddons(); }
std::string With(std::string s, const std::string& a, const std::string& b) { const size_t i = s.find(a); return i == std::string::npos ? "" : s.replace(i, a.size(), b); }
} // namespace
} // namespace ncp_loader

using namespace ncp_loader;
extern "C" __declspec(dllexport) __declspec(noinline) int TestTarget(int a) { volatile int r = a; r = r * 2 + 1; return r; } // what both test plugins hook
int main(int argc, char** argv)
{
    if (argc < 3) return 2;
    MH_Initialize(); // as loader_main.cpp does before it loads plugins
    g_dir = std::string(argv[1]) + "\\"; const std::string pk = std::string(argv[2]) + "\\";
    CreateDirectoryA(Path("plugins").c_str(), nullptr);
    Write(Path("mw3ncp_config.ini"), "[Plugins]\r\nEnabled=0\r\n");
    g_core.modalShow = Show; g_core.modalUpdate = Update; g_core.modalTakeChoice = Take; g_core.modalIsShownOrQueued = Shown;
    const std::string one = Read(pk + "addon-dummy_addon-r1.json"), two = Read(pk + "addon-dummy_addon-r2.json"), dll = Path("plugins\\dummy_addon.dll");
    const std::string z1 = pk + "addon-dummy_addon-r1.zip", z2 = pk + "addon-dummy_addon-r2.zip";
    Publish("addon-dummy_addon-r1", z1, z1 + ".sig"); Publish("addon-dummy_addon-r2", z2, z2 + ".sig");

    Run(1); Check(g_asked == 0, "no list online: nothing happens");
    List("{\"id\":\"..\\\\evil\",\"name\":\"x\",\"tag\":\"addon-x-r1\",\"revision\":1,\"ncp\":[\"v0.0.7\"]}," + With(one, "addon-dummy_addon-r1", "v0.0.7-x64") + "," + With(one, "\"dummy_addon\"", "\"mw32011nsp_security\""));
    Run(1); Check(g_asked == 0, "bad names, NCP release tags and the mod's own parts are ignored");
    List(With(one, "v0.0.7-x64..", "v0.0.8-x64..")); Run(1); Check(g_asked == 0, "not offered on another NCP version");
    List(With(one, "\"revision\"", "\"until\": 1000, \"revision\"")); Run(1); Check(g_asked == 0, "not offered once it is over");
    const std::string sp = "C:\\game\\iw5sp.exe", mp = "C:\\game\\iw5mp.exe", gameSp = "\"game\":  \"sp\"";
    Check(one.find(gameSp) != std::string::npos, "the entry says which game it is for");
    List(one); g_exeForTest = mp; Run(1); Check(g_asked == 0 && !FileExists(dll), "a single player add-on is not offered in Multiplayer"); g_exeForTest = sp;
    List(With(one, gameSp, "\"game\": \"mp\"")); Run(1); Check(g_asked == 0, "nor one for Multiplayer in single player");
    List(With(one, gameSp, "\"x\": 1")); Run(1); Check(g_asked == 0, "an entry that does not say which game is ignored");
    List(With(one, gameSp, "\"game\": \"zm\"")); Run(1); Check(g_asked == 0, "or names one there is not");
    List(one); Run(2); Check(g_asked == 1 && !FileExists(dll), "no thanks: nothing downloaded");
    Run(1); Check(g_asked == 0, "and not asked again");

    List(With(one, "\"revision\"", "\"askAgainHours\": 24, \"revision\"")); Run(2); Check(g_asked == 0, "\"not now\": not asked again the same day");
    WritePrivateProfileStringA("Addons", "dummy_addon.skippedAt", std::to_string(static_cast<long long>(time(nullptr)) - 25 * 3600).c_str(), StatePath().c_str());
    Run(2); Check(g_asked == 1 && g_modal.find("not now") != std::string::npos, "but the next day");
    List(one);

    WritePrivateProfileStringA("Addons", nullptr, nullptr, StatePath().c_str());
    Publish("addon-dummy_addon-r1", z1, z2 + ".sig"); Run(1); Check(g_asked == 1 && !FileExists(dll) && g_modal.find("could not be installed") != std::string::npos, "wrong signature: refused");
    std::string bad = Read(z1); bad[bad.size() / 2] ^= 1; Write(pk + "bad.zip", bad);
    Publish("addon-dummy_addon-r1", pk + "bad.zip", z1 + ".sig"); Run(1); Check(g_asked == 1 && !FileExists(dll), "one changed bit: refused");
    Publish("addon-dummy_addon-r1", pk + "stray.zip", pk + "stray.zip.sig"); Run(1); Check(g_asked == 1 && !FileExists(dll) && !FileExists(Path("d3d9.dll")), "signed, but with a file outside plugins: refused");
    Publish("addon-dummy_addon-r1", pk + "unsigned_dll.zip", pk + "unsigned_dll.zip.sig"); Run(1); Check(g_asked == 1 && !FileExists(dll), "signed zip with an unsigned plugin: refused");
    Publish("addon-dummy_addon-r1", z1, z1 + ".sig"); g_web[std::string(kReleaseByTagApi) + "addon-dummy_addon-r1"] = "{\"assets\":[]}"; Run(1); Check(g_asked == 0, "no signed file on the release: not offered");

    Publish("addon-dummy_addon-r1", z1, z1 + ".sig"); Run(1);
    Check(g_asked == 1 && FileExists(dll) && FileExists(dll + ".sig") && Read(Path("plugins\\dummy_files\\sub\\a.txt")) == "one" && g_restarts == 1 && g_modal.find("Restart the game") != std::string::npos, "yes: installed, files in place");
    Check(!FileExists(Path("plugins\\dummy_files\\mine.ini")) && !FileExists(Path("plugins\\dummy_files\\skipme\\b.txt")), "settings and excluded files are not in the package");
    Run(1); Check(g_asked == 0, "installed: not offered again");
    const std::string rec = Path("plugins\\dummy_addon.addon"); const auto setGame = [&](const char* g) { WritePrivateProfileStringA("Addon", "game", g, rec.c_str()); };
    Check(ReadRecord("dummy_addon").game == "sp" && RecordValue(rec, "Addon", "game") == "sp" && AddonMayLoad("dummy_addon.dll"), "its record names the game");
    g_exeForTest = mp; Run(1); Check(g_asked == 0 && !AddonMayLoad("dummy_addon.dll"), "installed for single player: Multiplayer neither loads it nor asks again");
    LoadPlugins(); Check(!GetModuleHandleA("dummy_addon.dll"), "really not loaded there");
    setGame(nullptr); Check(!AddonMayLoad("dummy_addon.dll"), "a record that does not say counts as single player");
    setGame("both"); Check(AddonMayLoad("dummy_addon.dll"), "one for both loads in Multiplayer"); g_exeForTest = sp; Check(AddonMayLoad("dummy_addon.dll"), "and in single player");
    setGame("mp"); Check(!AddonMayLoad("dummy_addon.dll"), "one for Multiplayer does not load in single player"); setGame("sp");
    PrepareAddons(); g_exeForTest = mp; PrepareAddons(); Check(FileExists(dll), "starting Multiplayer does not delete it"); g_exeForTest = sp; WritePrivateProfileStringA("Addons", "UnfinishedStarts", "0", StatePath().c_str());

    CopyFileA(dll.c_str(), Path("plugins\\unsigned_one.dll").c_str(), FALSE);
    std::string t = Read(dll); t[t.size() - 1] ^= 1; Write(Path("plugins\\tampered.dll"), t); CopyFileA((dll + ".sig").c_str(), Path("plugins\\tampered.dll.sig").c_str(), FALSE);
    CopyFileA(dll.c_str(), Path("plugins\\vi_emotes.dll").c_str(), FALSE); CopyFileA((dll + ".sig").c_str(), Path("plugins\\vi_emotes.dll.sig").c_str(), FALSE);
    LoadPlugins(); // [Plugins] Enabled=0
    Check(!GetModuleHandleA("vi_emotes.dll"), "the emotes, signed or not, are not loaded into anything but the single player game (this test is not it)");
    DeleteFileA(Path("plugins\\vi_emotes.dll").c_str()); DeleteFileA(Path("plugins\\vi_emotes.dll.sig").c_str());
    Check(GetModuleHandleA("dummy_addon.dll") && !GetModuleHandleA("unsigned_one.dll") && !GetModuleHandleA("tampered.dll"), "loads without UNSECURED MODE; an unsigned and a changed plugin do not");
    List(two); Run(1); Check(g_asked == 1 && Read(Path("plugins\\dummy_files\\sub\\a.txt")) == "two", "a new revision is offered and replaces it while the old one runs");
    MW3NCP_LoadedPlugin lp = {}; int seen = 0; for (int i = 0; g_api_for_test()->GetLoadedPlugin(i, &lp); ++i) if (!strcmp(lp.fileName, "dummy_addon.dll") && lp.firstParty == 1) ++seen;
    Check(seen == 1 && !g_api_for_test()->IsUnsecuredMode(), "plugins can see what is loaded, and that it is ours");
    int (*volatile target)(int) = TestTarget;
    Check(target(10) == 121, "the plugin's hook works (21 + 100)");

    // --- Fix plugins, from the offer to the day the next version has it built in ---
    const std::string fix = Read(pk + "addon-fp1-r1.json"), zf = pk + "addon-fp1-r1.zip", fdll = Path("plugins\\fp1.dll"), frec = Path("plugins\\fp1.addon");
    Publish("addon-fp1-r1", zf, zf + ".sig");
    List(With(fix, "\"v0.0.7-x64\"", "\"v0.0.7-x64..\"")); Run(1); Check(g_asked == 0, "fix: without a last version it is ignored");
    List(With(fix, "\"fix\"", "\"mod\"")); Run(1); Check(g_asked == 0, "fix: an unknown kind is ignored");
    List(With(With(fix, "\"fp1\"", "\"plain\""), "x", "x")); Run(1); Check(g_asked == 0, "fix: only as fp and a number");
    List(With(fix, "\"kind\":  \"fix\"", "\"x\": 1")); Run(1); Check(g_asked == 0, "an ordinary add-on may not call itself fp1");
    g_version = "0.0.8-x64"; List(fix); Run(1); Check(g_asked == 0, "fix: not offered to the next version"); g_version = "0.0.7-x64";
    std::string status; static std::string* out = &status; g_core.setVersionStatus = [](const char* s) { *out = s; };
    List(two + "," + fix); Run(1);
    Check(g_asked == 1 && FileExists(fdll) && FileExists(frec) && g_modal.find("FIX FP1") != std::string::npos, "fix: offered by its number, installed");
    PublishStatus("Latest"); Check(status == "Latest + FP1", "the status line names it");
    WritePrivateProfileStringA("Addon", "revision", "2", Path("plugins\\dummy_addon.addon").c_str());
    Check(AddonMayLoad("fp1.dll"), "it may load"); HANDLE hold = INVALID_HANDLE_VALUE; Check(VerifyFirstPartySignature(fdll.c_str(), &hold), "its signature is right"); if (hold != INVALID_HANDLE_VALUE) CloseHandle(hold);
    TerminateHooksForTest(); // this process stands for the next start of the game, where each plugin is loaded once
    LoadPlugins(); Check(GetModuleHandleA("fp1.dll") && target(10) == 1121, "it shares the function with the other plugin (21 + 100 + 1000)");
    DeleteFileA(frec.c_str()); Check(!AddonMayLoad("fp1.dll"), "without its record it does not load");

    const auto unload = [&](const char* dll) { while (HMODULE m = GetModuleHandleA(dll)) if (!FreeLibrary(m)) break; }; // the next start of the game: nothing is loaded yet
    { Record r; const std::string f = frec; WritePrivateProfileStringA("Addon", "revision", "1", f.c_str()); WritePrivateProfileStringA("Addon", "name", "x", f.c_str()); WritePrivateProfileStringA("Addon", "ncp", "v0.0.7-x64", f.c_str()); WritePrivateProfileStringA("Files", "0", "plugins\\fp1.dll", f.c_str()); WritePrivateProfileStringA("Files", "1", "plugins\\fp1.dll.sig", f.c_str()); WritePrivateProfileStringA("Files", "2", "d3d9.dll", f.c_str()); WritePrivateProfileStringA("Files", "3", "plugins\\..\\keep.txt", f.c_str()); WritePrivateProfileStringA("Files", "4", "plugins\\mw32011ncp.dll", f.c_str()); }
    Write(Path("d3d9.dll"), "x"); Write(Path("keep.txt"), "x"); Write(Path("plugins\\mw32011ncp.dll"), "x");
    TerminateHooksForTest(); unload("fp1.dll");
    PrepareAddons(); Check(FileExists(fdll) && AddonMayLoad("fp1.dll"), "same NCP version at the next start: it stays");
    g_version = "0.0.8-x64"; Check(!AddonMayLoad("fp1.dll"), "next NCP version: it does not load");
    PrepareAddons(); Check(!FileExists(fdll) && !FileExists(fdll + ".sig") && !FileExists(frec), "and is deleted");
    Check(FileExists(Path("d3d9.dll")) && FileExists(Path("keep.txt")) && FileExists(Path("plugins\\mw32011ncp.dll")) && FileExists(dll), "nothing of the game, of NCP or of other add-ons is deleted with it, whatever its record says");
    PublishStatus("Latest"); Check(status == "Latest", "the status line no longer names it"); g_version = "0.0.7-x64";

    // --- Taking one back ---
    List(fix); WritePrivateProfileStringA("Addons", nullptr, nullptr, StatePath().c_str()); Run(1); Check(g_asked == 1 && FileExists(fdll), "installed again");
    const std::string all = Narrow(kAddonsUrl); g_web[all] = "{\"schema\":1,\"addons\":[],\"remove\":[{\"id\":\"fp1\",\"upTo\":1},{\"id\":\"..\\\\x\",\"upTo\":9},{\"id\":\"dummy_addon\",\"upTo\":1}]}";
    Run(1); Check(g_modal.find("taken back") != std::string::npos && !AddonMayLoad("fp1.dll") && AddonMayLoad("dummy_addon.dll"), "taken back: told so, does not load any more; a newer revision of another one is not touched");
    g_modal.clear(); Run(1); Check(g_modal.empty(), "said once");
    PrepareAddons(); Check(!FileExists(fdll) && !FileExists(frec), "deleted at the next start");

    // --- Expiry: an event that is over. A real one, that runs out while the test waits ---
    TerminateHooksForTest(); unload("dummy_addon.dll"); PrepareAddons(); RemoveAddon("dummy_addon", "for the test"); Check(!FileExists(dll), "a clean start");

    // --- Two in one start (v0.0.8 got stuck for ever after the first one) ---
    WritePrivateProfileStringA("Addons", nullptr, nullptr, StatePath().c_str()); List(two + "," + fix); Run(1);
    Check(g_asked == 2 && FileExists(fdll) && FileExists(dll) && g_restarts == 1, "two in one start: both asked about, both installed, one restart");
    RemoveAddon("dummy_addon", "for the test"); RemoveAddon("fp1", "for the test"); WritePrivateProfileStringA("Addons", nullptr, nullptr, StatePath().c_str());
    Publish("addon-fp1-r1", zf, z2 + ".sig"); g_noTo = "Dummy"; Run(1);
    Check(g_asked == 2 && !FileExists(fdll) && !FileExists(dll), "the first one fails and the second is declined: the A that closed the notice is not a yes to it");
    g_noTo.clear(); Publish("addon-fp1-r1", zf, zf + ".sig"); WritePrivateProfileStringA("Addons", nullptr, nullptr, StatePath().c_str()); Check(!FileExists(dll) && !FileExists(fdll), "a clean start again");
    const auto expires = [&](const std::string& entry, int in) { return With(entry, "\"revision\"", "\"until\": " + std::to_string(static_cast<long long>(time(nullptr)) + in) + ", \"leaves\": [\"plugins\\\\dummy_files\\\\save.txt\", \"plugins\\\\dummy_save.txt\"], \"revision\""); };
    const auto rest = [&] { std::vector<std::string> f; ListFiles(Path("plugins\\"), "", f); std::string s; for (const std::string& n : f) if (n.find("dummy") != std::string::npos) s += n + " "; return s; };
    List(With(two, "\"revision\"", "\"leaves\": [\"plugins\\\\..\\\\iw5sp.exe\"], \"revision\"")); Run(1); Check(g_asked == 0, "an entry that names files outside plugins as its own is ignored");
    List(With(two, "\"revision\"", "\"leaves\": [\"plugins\\\\mw32011ncp.dll\"], \"revision\"")); Run(1); Check(g_asked == 0, "or the mod itself");
    const auto quiet = [] { WritePrivateProfileStringA("Addons", "UnfinishedStarts", "0", StatePath().c_str()); }; // a start that ended normally (StartEndedNormally says so once in the life of a process, and this one stands for many)
    quiet(); const time_t over = time(nullptr) + 25; List(expires(two, 25)); Run(1); Check(g_asked == 1 && FileExists(dll) && time(nullptr) < over - 5, "installed, some seconds before it expires");
    Write(Path("plugins\\dummy_files\\save.txt"), "mine"); Write(Path("plugins\\dummy_save.txt"), "mine"); Write(Path("plugins\\other_dummy_file.txt"), "somebody else's");
    FinishPendingUpdateWork(); PrepareAddons(); LoadPlugins(); Check(GetModuleHandleA("dummy_addon.dll") && target(10) == 121, "the game starts before that: it loads and works"); quiet();
    while (time(nullptr) <= over) Sleep(200); Check(target(10) == 121 && FileExists(dll), "it expires while the game runs: nothing is pulled away from under it");
    Run(1); Check(g_asked == 0, "and it is not offered any more"); Check(!AddonMayLoad("dummy_addon.dll"), "nor would it load again");
    TerminateHooksForTest(); unload("dummy_addon.dll"); FinishPendingUpdateWork(); PrepareAddons();
    Check(!FileExists(dll) && !FileExists(Path("plugins\\dummy_addon.addon")) && rest() == "other_dummy_file.txt " && GetFileAttributesA(Path("plugins\\dummy_files").c_str()) == INVALID_FILE_ATTRIBUTES, "the next start: deleted from the disk, with its folders and what it wrote itself; somebody else's file stays");
    LoadPlugins(); Check(!GetModuleHandleA("dummy_addon.dll") && target(10) == 21, "and the game runs without it"); Run(1); Check(g_asked == 0, "and stays without it");

    // One that cannot be deleted at once (another program has it open): it does not load all the same, and goes at a later start.
    List(expires(two, 2)); Run(1); Check(g_asked == 1 && FileExists(dll), "installed once more"); Sleep(2500);
    HANDLE busy = CreateFileA(dll.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr); FinishPendingUpdateWork(); PrepareAddons(); LoadPlugins();
    Check(FileExists(dll) && FileExists(Path("plugins\\dummy_addon.addon")) && !GetModuleHandleA("dummy_addon.dll"), "expired but held open: still there, not loaded"); CloseHandle(busy);
    TerminateHooksForTest(); PrepareAddons(); Check(!FileExists(dll) && !FileExists(Path("plugins\\dummy_addon.addon")), "and deleted at the start after that"); quiet();

    // --- A live event: whoever takes it is asked about the emote packs they do not have ---
    {
        const std::string ev = With(two, "\"revision\"", "\"emotes\": true, \"revision\""), st = StatePath(); const auto clean = [&] { TerminateHooksForTest(); DeleteFileA(dll.c_str()); DeleteFileA((dll + ".sig").c_str()); DeleteFileA(Path("plugins\\dummy_addon.addon").c_str()); WritePrivateProfileStringA("Addons", nullptr, nullptr, st.c_str()); };
        const auto wanted = [&] { return static_cast<int>(GetPrivateProfileIntA("Emotes", "Fetch", 0, st.c_str())); }; const auto forget = [&] { WritePrivateProfileStringA("Emotes", nullptr, nullptr, st.c_str()); }; Check(!ev.empty(), "an entry with emotes");
        List(ev); clean(); Run(1); Check(g_asked == 1 && !wanted() && FileExists(dll), "emotes: without the emote plugin nobody is asked about them");
        Write(Path("plugins\\vi_emotes.dll"), "x"); clean(); Run(1); Check(g_asked == 3 && wanted() == 3 && FileExists(dll), "emotes: asked about both packs, both wanted, and the event is installed");
        clean(); Run(1); Check(g_asked == 1 && wanted() == 3, "emotes: not asked again about what is on its way"); forget();
        g_noTo = "LARGE PACK"; clean(); Run(1); Check(g_asked == 3 && wanted() == 1 && FileExists(dll), "emotes: only the standard pack"); forget();
        g_noTo = "STANDARD PACK"; clean(); Run(1); Check(g_asked == 2 && !wanted() && FileExists(dll), "emotes: none, and the event is installed all the same");
        for (const char* d : { "plugins\\vi_emotes", "plugins\\vi_emotes\\scripts", "plugins\\vi_emotes\\scripts\\lib" }) CreateDirectoryA(Path(d).c_str(), nullptr); Write(Path("plugins\\vi_emotes\\scripts\\lib\\vi_emotes_rdr.luau"), "x");
        g_noTo.clear(); clean(); Run(1); Check(g_asked == 2 && wanted() == 2, "emotes: with the standard pack here, only the large one is asked about"); forget();
        Write(Path("mw3ncp_config.ini"), "[Plugins]\r\nEnabled=0\r\nEmotesEnabled=0\r\n"); clean(); Run(1); Check(g_asked == 1 && !wanted(), "emotes: turned off, so nobody is asked"); Write(Path("mw3ncp_config.ini"), "[Plugins]\r\nEnabled=0\r\n");
        List(two); clean(); Run(1); Check(g_asked == 1 && !wanted(), "emotes: an add-on that does not say so does not ask"); clean(); DeleteFileA(Path("plugins\\vi_emotes.dll").c_str()); quiet();
    }

    // --- An add-on that crashes the game while it starts ---
    List(fix); WritePrivateProfileStringA("Addons", nullptr, nullptr, StatePath().c_str()); Run(1); WritePrivateProfileStringA("Addons", "UnfinishedStarts", "0", StatePath().c_str());
    PrepareAddons(); Check(AddonMayLoad("fp1.dll"), "crash guard: first start");
    PrepareAddons(); Check(AddonMayLoad("fp1.dll"), "one crash: still loads");
    PrepareAddons(); Check(!AddonMayLoad("fp1.dll"), "two in a row: left out");
    PrepareAddons(); Check(AddonMayLoad("fp1.dll"), "and tried again after that");
    StartEndedNormally(); PrepareAddons(); PrepareAddons(); Check(AddonMayLoad("fp1.dll"), "a normal exit starts the count again");

    // An install cut off half way: files staged, ready marker written. Nothing else is offered, the next start finishes it.
    CreateDirectoryA(UpdateDir().c_str(), nullptr); CreateDirectoryA(StagedDir().c_str(), nullptr); CreateDirectoryA((StagedDir() + "plugins").c_str(), nullptr);
    Write(StagedDir() + "plugins\\late.txt", "x"); AppendLine(ReadyMarker(), "t"); WritePrivateProfileStringA("Addons", nullptr, nullptr, StatePath().c_str());
    Run(1); Check(g_asked == 0 && FileExists(StagedDir() + "plugins\\late.txt"), "a waiting install is left alone");
    FinishPendingUpdateWork(); Check(FileExists(Path("plugins\\late.txt")) && !FileExists(ReadyMarker()), "and finished at the next start");
    printf(g_failed ? "%d FAILED\n" : "add-ons: all passed\n", g_failed);
    return g_failed ? 1 : 0;
}
