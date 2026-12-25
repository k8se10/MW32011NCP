// Offline test of signed add-ons: packages made by tools/package_addon.ps1 go through the updater's real offer, signature
// check, unpack and install, then through the loader's real plugin loading. Only the network and the in-game notice are
// stand-ins. Run by loader/tests/run_addon_test.bat (needs the signing key, so on the maintainer's PC only).
#define NCP_UPDATER_OFFLINE_TEST
#define NCP_UPDATER_CURRENT_VERSION "0.0.7-x64"
#include "../src/update_checker.cpp"
#include <cstdarg>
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
void Show(int, const char* t, unsigned f) { g_modal = t; if (f == kFlagCancelable) ++g_asked; }
int Update(int, const char* t, unsigned) { g_modal = t; return 1; }
int Take(int) { return g_answer; }
int Shown(int) { return 1; }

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
void Run(int answer) { g_answer = answer; g_asked = 0; g_modal.clear(); Version v{}; ParseVersion(NCP_UPDATER_CURRENT_VERSION, v, true); g_modalTag = kAddonModalTag; CheckForAddons(v); }
std::string With(std::string s, const std::string& a, const std::string& b) { const size_t i = s.find(a); return i == std::string::npos ? "" : s.replace(i, a.size(), b); }
} // namespace
} // namespace ncp_loader

using namespace ncp_loader;
int main(int argc, char** argv)
{
    if (argc < 3) return 2;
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
    List(With(one, "\"revision\"", "\"game\": \"mp\", \"revision\"")); Run(1); Check(g_asked == 0, "not offered in the other game");
    List(one); Run(2); Check(g_asked == 1 && !FileExists(dll), "no thanks: nothing downloaded");
    Run(1); Check(g_asked == 0, "and not asked again");

    WritePrivateProfileStringA("Addons", nullptr, nullptr, StatePath().c_str());
    Publish("addon-dummy_addon-r1", z1, z2 + ".sig"); Run(1); Check(g_asked == 1 && !FileExists(dll) && g_modal.find("could not be installed") != std::string::npos, "wrong signature: refused");
    std::string bad = Read(z1); bad[bad.size() / 2] ^= 1; Write(pk + "bad.zip", bad);
    Publish("addon-dummy_addon-r1", pk + "bad.zip", z1 + ".sig"); Run(1); Check(g_asked == 1 && !FileExists(dll), "one changed bit: refused");
    Publish("addon-dummy_addon-r1", pk + "stray.zip", pk + "stray.zip.sig"); Run(1); Check(g_asked == 1 && !FileExists(dll) && !FileExists(Path("d3d9.dll")), "signed, but with a file outside plugins: refused");
    Publish("addon-dummy_addon-r1", pk + "unsigned_dll.zip", pk + "unsigned_dll.zip.sig"); Run(1); Check(g_asked == 1 && !FileExists(dll), "signed zip with an unsigned plugin: refused");
    Publish("addon-dummy_addon-r1", z1, z1 + ".sig"); g_web[std::string(kReleaseByTagApi) + "addon-dummy_addon-r1"] = "{\"assets\":[]}"; Run(1); Check(g_asked == 0, "no signed file on the release: not offered");

    Publish("addon-dummy_addon-r1", z1, z1 + ".sig"); Run(1);
    Check(g_asked == 1 && FileExists(dll) && FileExists(dll + ".sig") && Read(Path("plugins\\dummy_files\\sub\\a.txt")) == "one" && g_modal.find("Restart the game") != std::string::npos, "yes: installed, files in place");
    Check(!FileExists(Path("plugins\\dummy_files\\mine.ini")) && !FileExists(Path("plugins\\dummy_files\\skipme\\b.txt")), "settings and excluded files are not in the package");
    Run(1); Check(g_asked == 0, "installed: not offered again");

    CopyFileA(dll.c_str(), Path("plugins\\unsigned_one.dll").c_str(), FALSE);
    std::string t = Read(dll); t[t.size() - 1] ^= 1; Write(Path("plugins\\tampered.dll"), t); CopyFileA((dll + ".sig").c_str(), Path("plugins\\tampered.dll.sig").c_str(), FALSE);
    LoadPlugins(); // [Plugins] Enabled=0
    Check(GetModuleHandleA("dummy_addon.dll") && !GetModuleHandleA("unsigned_one.dll") && !GetModuleHandleA("tampered.dll"), "loads without UNSECURED MODE; an unsigned and a changed plugin do not");
    List(two); Run(1); Check(g_asked == 1 && Read(Path("plugins\\dummy_files\\sub\\a.txt")) == "two", "a new revision is offered and replaces it while the old one runs");

    // An install cut off half way: files staged, ready marker written. Nothing else is offered, the next start finishes it.
    CreateDirectoryA(UpdateDir().c_str(), nullptr); CreateDirectoryA(StagedDir().c_str(), nullptr); CreateDirectoryA((StagedDir() + "plugins").c_str(), nullptr);
    Write(StagedDir() + "plugins\\late.txt", "x"); AppendLine(ReadyMarker(), "t"); WritePrivateProfileStringA("Addons", nullptr, nullptr, StatePath().c_str());
    Run(1); Check(g_asked == 0 && FileExists(StagedDir() + "plugins\\late.txt"), "a waiting install is left alone");
    FinishPendingUpdateWork(); Check(FileExists(Path("plugins\\late.txt")) && !FileExists(ReadyMarker()), "and finished at the next start");
    printf(g_failed ? "%d FAILED\n" : "add-ons: all passed\n", g_failed);
    return g_failed ? 1 : 0;
}
