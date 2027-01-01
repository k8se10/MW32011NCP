// Update checker and version status (2026-12-08). Replaces the old "this build may be outdated" modal, which only
// guessed from the build date. Runs on a background thread in the loader (d3d9.dll) so it works whatever the core
// mod's state:
//
//   1. GET versions.json from the repo's main branch (raw.githubusercontent.com; generic User-Agent, no account
//      details). It lists every release with its status (Latest, LTS, LTS candidate, Supported, Archived...) and the
//      update policy. It is generated from the GitHub Releases list plus release_policy.json by the
//      .github/workflows/versions-db.yml workflow -- edit release_policy.json, never versions.json.
//   2. Show this version's status in game (watermark, launch toast) via NcpCore_SetVersionStatus, and cache it in
//      mw3ncp_state.ini so the next launch shows it before the network answers. So an install of v0.0.3-x64 that
//      later becomes LTS shows "LTS" without any update.
//   3. If versions.json's "latest" is newer than this build (vMAJ.MIN.PATCH-x64; -x64 required, so the frozen x86
//      line is never offered): if that version's entry has "update": "required" AND this version is inside its
//      "requiredFor" ranges, download without asking. Otherwise ask (A/Enter = download, B/Esc = skip this version,
//      stored in mw3ncp_state.ini [Updater] SkippedVersion). A required update with no requiredFor applies to
//      nobody -- so an LTS line is never forced over unless a range names it.
//      Ranges: "vA..vB" (inclusive), "vA.." (A and later), "..vB" (B and earlier) or "vA"; -x64 optional.
//   4. Fetch that release from the GitHub API (/releases/tags/<tag>) and download its MW32011NCP-<tag>.zip to
//      ncp_update\, checking size and SHA-256 against the digest GitHub publishes for the asset (refused if there is
//      none) and against MW32011NCP-<tag>.zip.sig, the project's first-party signature, which GitHub cannot forge
//      (refused without one). Then unpack it with Windows' own tar.exe, and check the package (x64 d3d9.dll plus plugins\mw32011ncp.dll).
//   5. Install: each existing file is renamed aside (name.ncp-old -- a loaded DLL can be renamed, not overwritten)
//      and the new one moved in. *.ini files are never touched. The running game keeps the old code; the new
//      version is what loads next launch ("restart to finish"). Old files are deleted on the next start.
//      An install interrupted half way (game closed, crash) is finished at the next start, before anything loads,
//      using the ncp_update\ready marker.
//
// Signed add-ons (2026-12-25): plugins of our own that are released on their own schedule, between NCP releases. After
// the check above, addons.json (same repo, main branch) lists what is available. No file there means nothing to offer.
//   { "schema": 1, "addons": [ { "id": "example", "name": "Example", "about": "One line.", "tag": "addon-example-r1",
//     "revision": 1, "ncp": ["v0.0.7-x64.."], "game": "sp", "until": 1798761600 } ] }
//   id: the plugin's file name without .dll (a-z, 0-9, _). ncp: version ranges as above, at least one. game: "sp"
//   (Campaign, Spec Ops, Survival), "mp" or "both"; an entry that does not say is ignored. It is offered in that game only, and
//   where it is installed the other game does not load it. until: unix time at which it expires, absent for never: from then on it is
//   not offered, and wherever it is installed it is deleted from the disk, with all its files, at the next start of the
//   game before anything loads. leaves: files it writes by itself below plugins\, deleted along with it. askAgainHours: a player
//   who said no is asked again after this long, for things that are over soon; absent: never again for that revision.
//   emotes: true (v0.0.8 on): whoever says yes is also asked whether they want the emote packs they do not have yet.
// The player is always asked. The package is <tag>.zip plus <tag>.zip.sig on that GitHub release and goes through the
// same size, digest and signature checks and the same install as an update. It may only hold plugins\<id>.dll, its .sig
// (the loader loads it by that signature, see plugin_host.cpp) and files in subfolders of plugins\. Installed and
// skipped revisions are kept: what is installed in plugins\<id>.addon beside it, a "no" in mw3ncp_state.ini [Addons]. A
// higher revision is offered again. tools/package_addon.ps1 builds and signs the package.
//   "remove": [ { "id": "example", "upTo": 1 } ] beside "addons" takes a bad one back: revisions up to that one are not
//   loaded any more and are deleted at the next start.
//
// Fix plugins (2026-12-27): "kind": "fix", ids fp1, fp2... (FP1, FP2 to players), for emergencies only; the rules are in
// LTS_POLICY.md. Their "ncp" ranges must have an end: a fix is part of the next release, so the loader deletes it as soon
// as another NCP version runs. Never revised: a corrected fix gets the next number.
//
// If the game closes unexpectedly twice in a row while it starts, the third start leaves every add-on out, so a bad one
// can always be taken back or replaced.
//
// Turned off entirely (no network access, no status refresh) with [General] CheckForUpdates=0 in mw3ncp_config.ini.

#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <cstdio>
#include <io.h>
#include <cstring>
#include <cstdint>
#include <cctype>
#include <ctime>
#include <string>
#include <vector>
#include <utility>

#include "loader_common.h"
#include "restart_game.h"
#include "ncp_version.h"

// The running build's version. Overridable only so the updater can be exercised outside the game.
#ifndef NCP_UPDATER_CURRENT_VERSION
#define NCP_UPDATER_CURRENT_VERSION kModVersionString
#endif

namespace ncp_loader {
namespace {

constexpr const wchar_t* kVersionsDbUrl = L"https://raw.githubusercontent.com/k8se10/MW32011NCP/main/versions.json";
constexpr const wchar_t* kAddonsUrl = L"https://raw.githubusercontent.com/k8se10/MW32011NCP/main/addons.json";
constexpr const char* kReleaseByTagApi = "https://api.github.com/repos/k8se10/MW32011NCP/releases/tags/";
constexpr const char* kTrustedDownloadPrefix = "https://github.com/k8se10/MW32011NCP/releases/download/";
constexpr const char* kReleasesPage = "github.com/k8se10/MW32011NCP/releases";
constexpr uint64_t kMaxDownloadBytes = 1536ull * 1024 * 1024; // (a release file on GitHub ends at 2 GB)
constexpr int kModalTag = 0x4E435055; // 'NCPU'
constexpr int kAddonModalTag = 0x4E435041; // 'NCPA'
constexpr int kStartModalTag = 0x4E435053; // 'NCPS'
int g_modalTag = kModalTag; // whose modal the shared download code updates (one thread only)
constexpr unsigned kFlagCancelable = 1u, kFlagBusy = 2u, kFlagHold = 4u; // overlay_hud.h kModalFlag*
// While something is downloaded the player waits in the main menu. Nobody has to download anything: that is asked first, and
// "no" is always an answer. Whoever says yes has it to the end (since v0.0.8; one stray Esc threw it all away before). Only an
// LTS version lets its player put an update off meanwhile. No connection for two minutes ends it as well, and they can play.
constexpr unsigned kToTheEnd = kFlagBusy | kFlagHold;
unsigned g_working = kToTheEnd;
bool g_putOff = false; // they did

std::string Path(const char* rel) { return std::string(GameDir()) + rel; }
std::string UpdateDir() { return Path("ncp_update\\"); }
std::string StagedDir() { return Path("ncp_update\\staged\\"); }
std::string ReadyMarker() { return Path("ncp_update\\ready"); }
std::string OldFilesList() { return Path("ncp_update\\old_files.txt"); }

bool FileExists(const std::string& p)
{
    DWORD a = GetFileAttributesA(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring Widen(const std::string& s, UINT cp = CP_ACP)
{
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(cp, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(n > 0 ? n - 1 : 0, L'\0');
    if (n > 0) MultiByteToWideChar(cp, 0, s.c_str(), -1, &w[0], n);
    return w;
}

void RemoveTree(const std::string& dir) // dir with trailing backslash
{
    WIN32_FIND_DATAA fd;
    HANDLE f = FindFirstFileA((dir + "*").c_str(), &fd);
    if (f != INVALID_HANDLE_VALUE) {
        do {
            if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
            std::string p = dir + fd.cFileName;
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
                RemoveTree(p + "\\");
            } else if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                RemoveDirectoryA(p.c_str());
            } else {
                SetFileAttributesA(p.c_str(), FILE_ATTRIBUTE_NORMAL);
                DeleteFileA(p.c_str());
            }
        } while (FindNextFileA(f, &fd));
        FindClose(f);
    }
    RemoveDirectoryA(dir.c_str());
}

// Relative paths (backslashes) of every regular file under dir. Fails on a reparse point (links have no business in
// a release zip).
bool ListFiles(const std::string& dir, const std::string& rel, std::vector<std::string>& out)
{
    WIN32_FIND_DATAA fd;
    HANDLE f = FindFirstFileA((dir + rel + "*").c_str(), &fd);
    if (f == INVALID_HANDLE_VALUE) return true;
    bool ok = true;
    do {
        if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) { ok = false; break; }
        std::string r = rel + fd.cFileName;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!ListFiles(dir, r + "\\", out)) { ok = false; break; }
        } else {
            out.push_back(r);
        }
    } while (FindNextFileA(f, &fd));
    FindClose(f);
    return ok;
}

bool EndsWithI(const std::string& s, const char* suffix)
{
    size_t n = strlen(suffix);
    return s.size() >= n && _stricmp(s.c_str() + s.size() - n, suffix) == 0;
}

void AppendLine(const std::string& file, const std::string& line)
{
    FILE* f = nullptr;
    if (fopen_s(&f, file.c_str(), "a") == 0 && f) {
        fprintf(f, "%s\n", line.c_str());
        fclose(f);
    }
}

void EnsureParentDirs(const std::string& fullPath)
{
    for (size_t i = strlen(GameDir()); i < fullPath.size(); ++i) {
        if (fullPath[i] == '\\') CreateDirectoryA(fullPath.substr(0, i).c_str(), nullptr);
    }
}

// Moves every staged file into the game folder (see the file comment). Returns true when all of them are in place.
bool ApplyStaged()
{
    std::vector<std::string> files;
    if (!ListFiles(StagedDir(), "", files) || files.empty()) {
        Log("[updater] staged update is empty or contains a link -- discarded");
        RemoveTree(StagedDir());
        DeleteFileA(ReadyMarker().c_str());
        return false;
    }
    bool allOk = true;
    for (const std::string& rel : files) {
        if (EndsWithI(rel, ".ini")) continue; // never replace a player's config/state
        const std::string src = StagedDir() + rel;
        const std::string dst = Path(rel.c_str());
        EnsureParentDirs(dst);
        bool asideOk = true;
        if (FileExists(dst)) {
            const std::string aside = dst + ".ncp-old";
            if (MoveFileExA(dst.c_str(), aside.c_str(), MOVEFILE_REPLACE_EXISTING)) {
                AppendLine(OldFilesList(), aside);
            } else {
                asideOk = false;
            }
        }
        if (!asideOk || !MoveFileExA(src.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED)) {
            Log("[updater] could not install %s (err=%lu)", rel.c_str(), GetLastError());
            allOk = false;
        }
    }
    if (allOk) {
        RemoveTree(StagedDir());
        DeleteFileA(ReadyMarker().c_str());
        Log("[updater] update installed (%zu files); it loads next launch", files.size());
    }
    return allOk;
}

// ---- Versions and flags ----------------------------------------------------------------------------------------

struct Version { int v[3]; };

// "v0.0.5-x64", "0.0.5". requireX64: the -x64 suffix must be present (release tags).
bool ParseVersion(const char* s, Version& out, bool requireX64)
{
    if (!s) return false;
    while (*s == ' ') ++s;
    if (*s == 'v' || *s == 'V') ++s;
    for (int i = 0; i < 3; ++i) {
        if (*s < '0' || *s > '9') return false;
        int n = 0;
        while (*s >= '0' && *s <= '9') { n = n * 10 + (*s - '0'); if (n > 100000) return false; ++s; }
        out.v[i] = n;
        if (i < 2) { if (*s != '.') return false; ++s; }
    }
    if (*s == '\0') return !requireX64;
    return _stricmp(s, "-x64") == 0;
}

int Compare(const Version& a, const Version& b)
{
    for (int i = 0; i < 3; ++i) {
        if (a.v[i] != b.v[i]) return a.v[i] < b.v[i] ? -1 : 1;
    }
    return 0;
}

bool InRange(const std::string& r, const Version& cur)
{
    size_t dots = r.find("..");
    Version lo{}, hi{};
    if (dots == std::string::npos) return ParseVersion(r.c_str(), lo, false) && Compare(cur, lo) == 0;
    std::string a = r.substr(0, dots), b = r.substr(dots + 2);
    bool haveLo = !a.empty(), haveHi = !b.empty();
    if ((haveLo && !ParseVersion(a.c_str(), lo, false)) || (haveHi && !ParseVersion(b.c_str(), hi, false))) return false;
    return (!haveLo || Compare(cur, lo) >= 0) && (!haveHi || Compare(cur, hi) <= 0);
}

// ---- Minimal JSON reader (versions.json and the GitHub release object) -------------------------------------------------------

struct JVal {
    enum Type { Null, Bool, Num, Str, Arr, Obj } type = Null;
    std::string str;
    double num = 0;
    std::vector<JVal> arr;
    std::vector<std::pair<std::string, JVal>> obj;
    const JVal* Get(const char* key) const
    {
        for (const auto& kv : obj) if (kv.first == key) return &kv.second;
        return nullptr;
    }
};

struct JParser {
    const char* p;
    const char* end;
    int depth = 0;
    void Ws() { while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) ++p; }
    static void PutUtf8(std::string& out, unsigned cp)
    {
        if (cp < 0x80) out += static_cast<char>(cp);
        else if (cp < 0x800) { out += static_cast<char>(0xC0 | (cp >> 6)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { out += static_cast<char>(0xE0 | (cp >> 12)); out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
        else { out += static_cast<char>(0xF0 | (cp >> 18)); out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F)); out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
    }
    bool Hex4(unsigned& out)
    {
        if (end - p < 4) return false;
        out = 0;
        for (int i = 0; i < 4; ++i) {
            char c = *p++;
            out <<= 4;
            if (c >= '0' && c <= '9') out |= c - '0';
            else if (c >= 'a' && c <= 'f') out |= c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') out |= c - 'A' + 10;
            else return false;
        }
        return true;
    }
    bool String(std::string& out)
    {
        if (p >= end || *p != '"') return false;
        ++p;
        while (p < end && *p != '"') {
            if (*p != '\\') { out += *p++; continue; }
            if (++p >= end) return false;
            char e = *p++;
            switch (e) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                unsigned cp;
                if (!Hex4(cp)) return false;
                if (cp >= 0xD800 && cp < 0xDC00 && end - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                    p += 2;
                    unsigned lo;
                    if (!Hex4(lo)) return false;
                    if (lo >= 0xDC00 && lo < 0xE000) cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                }
                PutUtf8(out, cp);
                break;
            }
            default: return false;
            }
        }
        if (p >= end) return false;
        ++p;
        return true;
    }
    bool Value(JVal& v)
    {
        if (++depth > 32) return false;
        Ws();
        if (p >= end) return false;
        bool ok = true;
        if (*p == '{') {
            v.type = JVal::Obj;
            ++p; Ws();
            if (p < end && *p == '}') { ++p; }
            else for (;;) {
                Ws();
                std::pair<std::string, JVal> kv;
                if (!String(kv.first)) { ok = false; break; }
                Ws();
                if (p >= end || *p != ':') { ok = false; break; }
                ++p;
                if (!Value(kv.second)) { ok = false; break; }
                v.obj.push_back(std::move(kv));
                Ws();
                if (p < end && *p == ',') { ++p; continue; }
                if (p < end && *p == '}') { ++p; break; }
                ok = false; break;
            }
        } else if (*p == '[') {
            v.type = JVal::Arr;
            ++p; Ws();
            if (p < end && *p == ']') { ++p; }
            else for (;;) {
                JVal item;
                if (!Value(item)) { ok = false; break; }
                v.arr.push_back(std::move(item));
                Ws();
                if (p < end && *p == ',') { ++p; continue; }
                if (p < end && *p == ']') { ++p; break; }
                ok = false; break;
            }
        } else if (*p == '"') {
            v.type = JVal::Str;
            ok = String(v.str);
        } else if (end - p >= 4 && !strncmp(p, "true", 4)) { v.type = JVal::Bool; v.num = 1; p += 4; }
        else if (end - p >= 5 && !strncmp(p, "false", 5)) { v.type = JVal::Bool; p += 5; }
        else if (end - p >= 4 && !strncmp(p, "null", 4)) { p += 4; }
        else {
            char* numEnd = nullptr;
            std::string tmp(p, static_cast<size_t>(end - p < 64 ? end - p : 64));
            v.num = strtod(tmp.c_str(), &numEnd);
            if (numEnd == tmp.c_str()) ok = false;
            else { v.type = JVal::Num; p += numEnd - tmp.c_str(); }
        }
        --depth;
        return ok;
    }
};

// ---- Installed add-ons: plugins\<id>.addon -----------------------------------------------------------------------

std::string StatePath() { return Path("mw3ncp_state.ini"); }
std::string RecordRel(const std::string& id) { return "plugins\\" + id + ".addon"; }

// fp1, fp2, fp27: a fix plugin's id. No other add-on may have one.
bool IsFixId(const std::string& id)
{
    if (id.size() < 3 || id.size() > 7 || _strnicmp(id.c_str(), "fp", 2) != 0 || id[2] == '0') return false;
    for (size_t i = 2; i < id.size(); ++i) if (id[i] < '0' || id[i] > '9') return false;
    return true;
}
std::string Upper(std::string s) { for (char& c : s) if (c >= 'a' && c <= 'z') c -= 32; return s; }

// Every range names its last version ("v0.0.7-x64" or "a..b", not "a..").
bool HasEnd(const std::vector<std::string>& ranges)
{
    for (const std::string& r : ranges) {
        const size_t dots = r.find("..");
        Version v{};
        if (!ParseVersion(dots == std::string::npos ? r.c_str() : r.c_str() + dots + 2, v, false)) return false;
    }
    return !ranges.empty();
}
bool FitsAny(const std::vector<std::string>& ranges, const Version& cur)
{
    for (const std::string& r : ranges) if (InRange(r, cur)) return true;
    return false;
}

// "sp", "mp" or "both". Anything else is no game at all.
bool KnownGame(const std::string& game) { return game == "sp" || game == "mp" || game == "both"; }
#ifdef NCP_UPDATER_OFFLINE_TEST
std::string g_exeForTest = "C:\\game\\iw5sp.exe";
#endif
bool RunningGameIs(const std::string& game)
{
    if (game == "both") return true;
#ifdef NCP_UPDATER_OFFLINE_TEST
    const std::string exe = g_exeForTest;
#else
    char exe[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
#endif
    return KnownGame(game) && EndsWithI(exe, ("\\iw5" + game + ".exe").c_str());
}

struct Record { bool known = false; std::string game; int revision = 0, withdrawn = 0; int64_t removeAt = 0; std::vector<std::string> ncp, files; };

std::string RecordValue(const std::string& file, const char* section, const char* key)
{
    char v[1024] = {};
    GetPrivateProfileStringA(section, key, "", v, sizeof(v), file.c_str());
    return v;
}
Record ReadRecord(const std::string& id, bool withFiles = false)
{
    Record r;
    const std::string file = Path(RecordRel(id).c_str());
    if (!FileExists(file)) return r;
    r.revision = atoi(RecordValue(file, "Addon", "revision").c_str());
    r.withdrawn = atoi(RecordValue(file, "Addon", "withdrawn").c_str());
    r.removeAt = _strtoi64(RecordValue(file, "Addon", "removeAt").c_str(), nullptr, 10);
    r.game = RecordValue(file, "Addon", "game");
    if (!KnownGame(r.game)) r.game = "sp"; // where nearly all of them belong, and never by mistake in Multiplayer
    const std::string all = RecordValue(file, "Addon", "ncp");
    for (size_t i = 0; i < all.size();) { size_t e = all.find(',', i); if (e == std::string::npos) e = all.size(); if (e > i) r.ncp.push_back(all.substr(i, e - i)); i = e + 1; }
    for (int i = 0; withFiles && i < 100000; ++i) {
        const std::string f = RecordValue(file, "Files", std::to_string(i).c_str());
        if (f.empty()) break;
        r.files.push_back(f);
    }
    r.known = r.revision > 0;
    return r;
}

// Only ever an add-on's own kind of file: below plugins\, never outside it, never the mod itself.
bool MayDelete(const std::string& rel)
{
    if (_strnicmp(rel.c_str(), "plugins\\", 8) != 0 || rel.find("..") != std::string::npos || rel.find(':') != std::string::npos || rel.find('/') != std::string::npos) return false;
    return _strnicmp(rel.c_str() + 8, "mw32011", 7) != 0;
}

std::vector<std::string> InstalledIds()
{
    std::vector<std::string> ids;
    WIN32_FIND_DATAA fd;
    HANDLE f = FindFirstFileA(Path("plugins\\*.addon").c_str(), &fd);
    if (f == INVALID_HANDLE_VALUE) return ids;
    do {
        const std::string n = fd.cFileName;
        if (EndsWithI(n, ".addon")) ids.push_back(n.substr(0, n.size() - 6));
    } while (FindNextFileA(f, &fd));
    FindClose(f);
    return ids;
}

// Deletes an add-on: the files its record lists, except those another installed add-on lists too, then empty folders.
void RemoveAddon(const std::string& id, const char* why)
{
    const Record r = ReadRecord(id, true);
    std::vector<std::string> keep;
    for (const std::string& other : InstalledIds()) {
        if (_stricmp(other.c_str(), id.c_str()) == 0) continue;
        const Record o = ReadRecord(other, true);
        keep.insert(keep.end(), o.files.begin(), o.files.end());
    }
    bool all = true;
    for (const std::string& rel : r.files) {
        bool shared = !MayDelete(rel);
        for (const std::string& k : keep) shared = shared || _stricmp(k.c_str(), rel.c_str()) == 0;
        if (shared) continue;
        const std::string full = Path(rel.c_str());
        if (FileExists(full) && !DeleteFileA(full.c_str())) { all = false; Log("[addons] %s: could not delete %s (err=%lu)", id.c_str(), rel.c_str(), GetLastError()); continue; }
        for (std::string dir = rel.substr(0, rel.rfind('\\')); dir.size() > 7 && RemoveDirectoryA(Path(dir.c_str()).c_str()); dir = dir.substr(0, dir.rfind('\\'))) {}
    }
    if (all) DeleteFileA(Path(RecordRel(id).c_str()).c_str()); // else the next start tries again
    Log("[addons] %s r%d %s: %s", id.c_str(), r.revision, all ? "removed" : "only partly removed", why);
}

std::string InstalledFixes() // " + FP1 + FP2"
{
    std::string s;
    for (const std::string& id : InstalledIds()) if (IsFixId(id) && RunningGameIs(ReadRecord(id).game) && FileExists(Path("plugins\\") + id + ".dll")) s += " + " + Upper(id);
    return s;
}

bool g_leaveAddonsOut = false; // this start only, see BeginStart
bool g_updatedThisRun = false; // another NCP version is installed and starts next time
constexpr DWORD kStartIsOverMs = 90 * 1000;

// ---- HTTPS ---------------------------------------------------------------------------------------------------------

#ifdef NCP_UPDATER_OFFLINE_TEST // loader/tests/addon_test.cpp answers from local files instead
bool HttpGetString(const std::wstring& url, std::string& out, size_t maxBytes);
bool Download(const std::string& url, uint64_t expectedSize, const std::string& expectedSha256, const std::string& dest,
              const char* headline);
#else

struct HttpHandles {
    HINTERNET session = nullptr, connect = nullptr, request = nullptr;
    ~HttpHandles()
    {
        if (request) WinHttpCloseHandle(request);
        if (connect) WinHttpCloseHandle(connect);
        if (session) WinHttpCloseHandle(session);
    }
};

// Opens an HTTPS GET, follows redirects (WinHTTP's default never downgrades HTTPS to HTTP), requires status 200.
// from > 0 asks for the rest of a file only; whether the server did so is in partial (206), else it starts over (200).
bool HttpOpen(const std::wstring& url, HttpHandles& h, uint64_t& contentLength, uint64_t from = 0, bool* partial = nullptr)
{
    URL_COMPONENTS uc = { sizeof(uc) };
    wchar_t host[256] = {}, path[2048] = {};
    uc.lpszHostName = host; uc.dwHostNameLength = ARRAYSIZE(host);
    uc.lpszUrlPath = path; uc.dwUrlPathLength = ARRAYSIZE(path);
    wchar_t extra[1024] = {};
    uc.lpszExtraInfo = extra; uc.dwExtraInfoLength = ARRAYSIZE(extra);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc) || uc.nScheme != INTERNET_SCHEME_HTTPS) return false;
    std::wstring object = std::wstring(path) + extra;

    std::wstring agent = L"MW32011NCP-Updater/" + Widen(kModVersionString);
    h.session = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!h.session) h.session = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!h.session) return false;
    WinHttpSetTimeouts(h.session, 15000, 15000, 30000, 60000);
    h.connect = WinHttpConnect(h.session, host, uc.nPort, 0);
    if (!h.connect) return false;
    h.request = WinHttpOpenRequest(h.connect, L"GET", object.c_str(), nullptr, WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!h.request) return false;
    std::wstring headers = L"Accept: application/vnd.github+json, application/octet-stream\r\n";
    if (from) headers += L"Range: bytes=" + std::to_wstring(from) + L"-\r\n";
    if (!WinHttpSendRequest(h.request, headers.c_str(), static_cast<DWORD>(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) return false;
    if (!WinHttpReceiveResponse(h.request, nullptr)) return false;
    DWORD status = 0, size = sizeof(status);
    WinHttpQueryHeaders(h.request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
    if (partial) *partial = from && status == 206;
    if (status != 200 && !(from && partial && status == 206)) {
        Log("[updater] HTTP status %u", static_cast<unsigned int>(status));
        return false;
    }
    wchar_t lenBuf[32] = {};
    DWORD lenSize = sizeof(lenBuf);
    contentLength = 0;
    if (WinHttpQueryHeaders(h.request, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, lenBuf, &lenSize, WINHTTP_NO_HEADER_INDEX)) {
        contentLength = _wcstoui64(lenBuf, nullptr, 10);
    }
    return true;
}

bool HttpGetString(const std::wstring& url, std::string& out, size_t maxBytes)
{
    HttpHandles h;
    uint64_t len = 0;
    if (!HttpOpen(url, h, len)) return false;
    char buf[16384];
    for (;;) {
        DWORD got = 0;
        if (!WinHttpReadData(h.request, buf, sizeof(buf), &got)) return false;
        if (got == 0) break;
        out.append(buf, got);
        if (out.size() > maxBytes) return false;
    }
    return true;
}

#endif // NCP_UPDATER_OFFLINE_TEST

// ---- Modal (drawn by the core mod) ---------------------------------------------------------------------------------

unsigned g_shownFlags = 0; // of the last window of ours

void ModalShowOrUpdate(const char* text, unsigned flags)
{
    if (!g_core.modalShow) return;
    g_shownFlags = flags;
    if (!g_core.modalUpdate || !g_core.modalUpdate(g_modalTag, text, flags)) g_core.modalShow(g_modalTag, text, flags);
}

// Shows a prompt and waits for the answer. 1 = yes, 0 = no, -1 = no answer (dropped).
//
// Everything said here carries the same tag, and there is only ever one window to a tag. So a question may find an older one
// of ours still up (v0.0.8 did not look, 2027-01-01):
// - the held "installing" window of the add-on before: nothing the player presses closes it, and the question was never
//   shown, for good. It becomes the question now.
// - a notice ("could not be installed"): the question was not shown either, and the A that closed the notice was taken for a
//   yes to it. It is read first now, and what closed it does not count.
int AskPlayer(const char* text)
{
    while (!(g_shownFlags & kFlagBusy) && g_core.modalIsShownOrQueued && g_core.modalIsShownOrQueued(g_modalTag)) Sleep(100);
    if (g_core.modalTakeChoice) g_core.modalTakeChoice(g_modalTag);
    ModalShowOrUpdate(text, kFlagCancelable);
    for (;;) {
        Sleep(200);
        const int choice = g_core.modalTakeChoice ? g_core.modalTakeChoice(g_modalTag) : 0;
        if (choice == 1) return 1;
        if (choice == 2) return 0;
        if (g_core.modalIsShownOrQueued && !g_core.modalIsShownOrQueued(g_modalTag)) return -1;
    }
}

std::string Bar(int percent) { std::string b = "["; for (int i = 0; i < 25; ++i) b += i * 4 < percent ? '#' : '-'; return b + "]"; }
const char* HowToStop() { return g_working & kFlagCancelable ? "Esc / B: not now" : "The game goes on by itself when it is done."; }
bool PutOff() // asked for again and again while something is downloaded
{
    if (!g_putOff && (g_working & kFlagCancelable) && g_core.modalTakeChoice && g_core.modalTakeChoice(g_modalTag) == 2) { g_putOff = true; Log("[updater] put off by the player"); }
    return g_putOff;
}

// Everything is in place: the game closes and opens again by itself. Returns only when that was not possible.
#ifdef NCP_LOADER_TEST
int g_restarts = 0;
void Restart(const std::string&) { ++g_restarts; }
#else
void Restart(const std::string& what)
{
    ModalShowOrUpdate((what + "\n\nThe game closes and opens again now...").c_str(), kFlagBusy | kFlagHold);
    Sleep(4000);
    StartEndedNormally(); // (a start that ends early otherwise: the crash guard counts those)
    restart_game::Now([](const char* s) { Log("%s", s); });
}
#endif

int AskSuggested(const char* tag, const std::string& currentStatus)
{
    char text[1024];
    std::string yours = std::string("v") + NCP_UPDATER_CURRENT_VERSION;
    if (!currentStatus.empty()) yours += " (" + currentStatus + ")";
    sprintf_s(text,
        "MW32011NCP UPDATE AVAILABLE\n\n%s is out. You have %s.\nWhat's new: %s\n\n"
        "A / Enter: download and install it (you wait here, then the game opens again by itself)\n"
        "B / Esc: skip this version", tag, yours.c_str(), kReleasesPage);
    return AskPlayer(text);
}

// ---- Download, verify, unpack --------------------------------------------------------------------------------------

std::string ToHex(const unsigned char* bytes, size_t n)
{
    static const char* digits = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; ++i) { s += digits[bytes[i] >> 4]; s += digits[bytes[i] & 15]; }
    return s;
}

#ifndef NCP_UPDATER_OFFLINE_TEST
bool Download(const std::string& url, uint64_t expectedSize, const std::string& expectedSha256, const std::string& dest,
              const char* headline)
{
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return false;
    if (BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) != 0) { BCryptCloseAlgorithmProvider(alg, 0); return false; }

    FILE* f = nullptr;
    bool ok = expectedSize > 0 && expectedSize <= kMaxDownloadBytes && fopen_s(&f, dest.c_str(), "wb") == 0 && f;
    uint64_t total = 0;
    DWORD lastUiMs = 0;
    int lastPercent = -1;
    static char buf[65536];
    // A lost connection is picked up where it broke off, with growing pauses. The tries only run out when nothing at all
    // arrives any more: every one that brought something starts the count again.
    constexpr int kTries = 8;
    for (int failed = 0; ok && total < expectedSize && failed < kTries;) {
        if (failed) {
            char text[512];
            sprintf_s(text, "%s\n\nConnection lost at %d%%. Trying again...\n\n%s", headline, static_cast<int>(total * 100 / expectedSize), HowToStop());
            ModalShowOrUpdate(text, g_working);
            for (DWORD left = failed > 4 ? 30000u : 1000u << failed; left && !PutOff(); left -= (std::min)(left, 250ul)) Sleep((std::min)(left, 250ul));
        }
        if (PutOff()) { ok = false; break; }
        const uint64_t before = total;
        HttpHandles h;
        uint64_t len = 0;
        bool partial = false;
        if (HttpOpen(Widen(url, CP_UTF8), h, len, total, &partial)) {
            if (total && !partial) { // it sends the whole file again: so do we
                BCryptDestroyHash(hash);
                hash = nullptr;
                total = 0;
                if (BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) != 0 || _chsize_s(_fileno(f), 0) != 0 || fseek(f, 0, SEEK_SET) != 0) { ok = false; break; }
            }
            if (len != 0 && len != expectedSize - total) {
                Log("[updater] download size %llu does not match the release asset (%llu)", len, expectedSize - total);
                ok = false;
                break;
            }
            for (;;) {
                DWORD got = 0;
                if (!WinHttpReadData(h.request, buf, sizeof(buf), &got) || got == 0) break; // over, or broken off: total says which
                if (total + got > expectedSize) { ok = false; break; }
                if (fwrite(buf, 1, got, f) != got) { Log("[updater] could not write %s (disk full?)", dest.c_str()); ok = false; break; }
                total += got;
                BCryptHashData(hash, reinterpret_cast<PUCHAR>(buf), got, 0);
                const int percent = static_cast<int>(total * 100 / expectedSize);
                const DWORD now = GetTickCount();
                if (percent != lastPercent && now - lastUiMs >= 500) {
                    lastPercent = percent;
                    lastUiMs = now;
                    char text[512];
                    if (PutOff()) { ok = false; break; }
                    sprintf_s(text, "%s\n\nDownloading: %d%% (%llu / %llu MB)\n%s\n\n%s", headline, percent,
                        total / (1024 * 1024), expectedSize / (1024 * 1024), Bar(percent).c_str(), HowToStop());
                    ModalShowOrUpdate(text, g_working);
                }
#ifdef NCP_UPDATER_TEST_DROP_EVERY // loader/tests/download_test.cpp: the connection breaks after this many bytes
                if (total < expectedSize && total - before >= NCP_UPDATER_TEST_DROP_EVERY) break;
#endif
            }
        }
        if (total < expectedSize) Log("[updater] connection lost at %llu of %llu bytes", total, expectedSize);
        failed = total > before ? 1 : failed + 1;
    }
    if (f) fclose(f);
    unsigned char digest[32] = {};
    if (hash) BCryptFinishHash(hash, digest, sizeof(digest), 0);
    if (hash) BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(alg, 0);
    if (!ok || total != expectedSize) {
        Log("[updater] download failed after %llu of %llu bytes", total, expectedSize);
        return false;
    }
    const std::string actual = ToHex(digest, sizeof(digest));
    if (_stricmp(actual.c_str(), expectedSha256.c_str()) != 0) {
        Log("[updater] SHA-256 mismatch: got %s, release says %s -- discarded", actual.c_str(), expectedSha256.c_str());
        return false;
    }
    Log("[updater] downloaded %llu bytes, SHA-256 verified", total);
    return true;
}
#endif

bool RunHidden(std::wstring cmd, DWORD timeoutMs)
{
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return false;
    DWORD wait = WaitForSingleObject(pi.hProcess, timeoutMs);
    DWORD code = 1;
    if (wait == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code);
    else TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code == 0;
}

bool Unpack(const std::string& zip, const std::string& dir)
{
    wchar_t sys[MAX_PATH];
    UINT n = GetSystemDirectoryW(sys, MAX_PATH);
    if (n == 0 || n >= MAX_PATH - 32) return false;
    std::wstring wzip = Widen(zip), wdir = Widen(dir.substr(0, dir.size() - 1));
    std::wstring tar = std::wstring(sys) + L"\\tar.exe";
    if (GetFileAttributesW(tar.c_str()) != INVALID_FILE_ATTRIBUTES &&
        RunHidden(L"\"" + tar + L"\" -xf \"" + wzip + L"\" -C \"" + wdir + L"\"", 5 * 60 * 1000)) {
        return true;
    }
    // Windows without tar.exe (before 10 1803): PowerShell's Expand-Archive.
    auto quote = [](std::wstring s) { size_t i = 0; while ((i = s.find(L'\'', i)) != std::wstring::npos) { s.insert(i, 1, L'\''); i += 2; } return s; };
    std::wstring ps = std::wstring(sys) + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
    return RunHidden(L"\"" + ps + L"\" -NoProfile -NonInteractive -Command \"Expand-Archive -LiteralPath '" + quote(wzip) +
        L"' -DestinationPath '" + quote(wdir) + L"' -Force\"", 5 * 60 * 1000);
}

bool IsX64Dll(const std::string& path)
{
    FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "rb") != 0 || !f) return false;
    IMAGE_DOS_HEADER dos = {};
    IMAGE_NT_HEADERS64 nt = {};
    bool ok = fread(&dos, sizeof(dos), 1, f) == 1 && dos.e_magic == IMAGE_DOS_SIGNATURE && dos.e_lfanew > 0 &&
        fseek(f, dos.e_lfanew, SEEK_SET) == 0 && fread(&nt, sizeof(nt), 1, f) == 1 &&
        nt.Signature == IMAGE_NT_SIGNATURE && nt.FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64 &&
        (nt.FileHeader.Characteristics & IMAGE_FILE_DLL);
    fclose(f);
    return ok;
}

// ---- Signed release assets ------------------------------------------------------------------------------------------

struct SignedAsset { std::string url, sha, sigUrl, sigSha; uint64_t size = 0, sigSize = 0; };

// Finds <wantName> and <wantName>.sig on the GitHub release <tag>. False (and logged) unless both are usable: a GitHub
// download URL of this repo, a size and the sha256 digest GitHub computed.
bool FindSignedAsset(const std::string& tag, const std::string& wantName, SignedAsset& out)
{
    std::string json;
    if (!HttpGetString(Widen(std::string(kReleaseByTagApi) + tag, CP_UTF8), json, 4 * 1024 * 1024)) {
        Log("[updater] could not fetch release %s from GitHub (err=%lu)", tag.c_str(), GetLastError());
        return false;
    }
    JVal root;
    JParser parser{ json.data(), json.data() + json.size() };
    if (!parser.Value(root) || root.type != JVal::Obj) { Log("[updater] unreadable release data"); return false; }
    const JVal* assets = root.Get("assets");
    const std::string sigName = wantName + ".sig";
    if (assets && assets->type == JVal::Arr) {
        for (const JVal& a : assets->arr) {
            const JVal* name = a.Get("name");
            if (!name || name->type != JVal::Str) continue;
            const bool isSig = _stricmp(name->str.c_str(), sigName.c_str()) == 0;
            if (!isSig && _stricmp(name->str.c_str(), wantName.c_str()) != 0) continue;
            const JVal* u = a.Get("browser_download_url");
            const JVal* d = a.Get("digest");
            const JVal* sz = a.Get("size");
            if (u && u->type == JVal::Str) (isSig ? out.sigUrl : out.url) = u->str;
            if (d && d->type == JVal::Str && d->str.compare(0, 7, "sha256:") == 0) (isSig ? out.sigSha : out.sha) = d->str.substr(7);
            if (sz && sz->type == JVal::Num && sz->num > 0) (isSig ? out.sigSize : out.size) = static_cast<uint64_t>(sz->num);
        }
    }
    if (out.url.compare(0, strlen(kTrustedDownloadPrefix), kTrustedDownloadPrefix) != 0 || out.sha.size() != 64 || out.size == 0 ||
        out.size > kMaxDownloadBytes) {
        Log("[updater] %s has no usable %s asset (needs a GitHub download URL, size and sha256 digest) -- not offered",
            tag.c_str(), wantName.c_str());
        return false;
    }
    if (out.sigUrl.compare(0, strlen(kTrustedDownloadPrefix), kTrustedDownloadPrefix) != 0 || out.sigSha.size() != 64 || out.sigSize != 64) {
        Log("[updater] %s is not signed (no usable %s asset) -- not offered", tag.c_str(), sigName.c_str());
        return false;
    }
    return true;
}

// Downloads the zip and its signature, checks both and unpacks into a fresh staging area.
std::string g_whyNot; // for the player, when the last fetch failed for a reason they can do something about

bool FetchToStaging(const SignedAsset& asset, const char* headline)
{
    g_whyNot.clear();
    char text[512];
    g_putOff = false;
    sprintf_s(text, "%s\n\nDownloading: 0%%\n%s\n\n%s", headline, Bar(0).c_str(), HowToStop());
    ModalShowOrUpdate(text, g_working);

    // The zip, the unpacked files and, while they are swapped, the old ones: three times its size, and some to spare.
    ULARGE_INTEGER space = {};
    if (GetDiskFreeSpaceExA(GameDir(), &space, nullptr, nullptr) && space.QuadPart < asset.size * 3 + 256ull * 1024 * 1024) {
        g_whyNot = "There is not enough free disk space: it needs about " + std::to_string((asset.size * 3) / (1024 * 1024) + 256) + " MB.\n\n";
        Log("[updater] not enough disk space (%llu MB free)", space.QuadPart / (1024 * 1024));
        return false;
    }

    // Fresh staging area. old_files.txt stays: it may still list locked files from an earlier update.
    RemoveTree(StagedDir());
    DeleteFileA(ReadyMarker().c_str());
    CreateDirectoryA(UpdateDir().c_str(), nullptr);
    CreateDirectoryA(StagedDir().c_str(), nullptr);
    const std::string zip = UpdateDir() + "download.zip";
    const std::string zipSig = zip + ".sig";
    bool ok = Download(asset.url, asset.size, asset.sha, zip, headline) && Download(asset.sigUrl, asset.sigSize, asset.sigSha, zipSig, headline);
    HANDLE verified = INVALID_HANDLE_VALUE; // keeps the zip unchanged between the check and unpacking
    if (ok && !VerifyFirstPartySignature(zip.c_str(), &verified)) {
        Log("[updater] the release zip's first-party signature does not verify -- discarded");
        ok = false;
    }
    if (ok) {
        sprintf_s(text, "%s\n\nInstalling...", headline);
        ModalShowOrUpdate(text, kFlagBusy | kFlagHold);
        ok = Unpack(zip, StagedDir());
        if (!ok) Log("[updater] could not unpack the release zip");
    }
    if (verified != INVALID_HANDLE_VALUE) CloseHandle(verified);
    DeleteFileA(zipSig.c_str());
    DeleteFileA(zip.c_str());
    return ok;
}

// ---- The check --------------------------------------------------------------------------------------------------

void WaitForGameWindow()
{
    for (int i = 0; i < 360 && !FindGameWindow(); ++i) Sleep(500);
    Sleep(3000); // let the game's own startup modals (welcome, MP notice) queue first
    while (g_core.atMainMenu && !g_core.atMainMenu()) Sleep(1000); // never in the middle of a match: it waits until they are back
}

// Status label for one versions.json entry: its "label" when present, else a fixed wording for its "status".
std::string StatusLabel(const JVal& entry)
{
    const JVal* label = entry.Get("label");
    if (label && label->type == JVal::Str && !label->str.empty()) return label->str;
    const JVal* status = entry.Get("status");
    const std::string st = status && status->type == JVal::Str ? status->str : std::string();
    if (st == "latest") return "Latest";
    if (st == "lts") return "LTS";
    if (st == "lts-candidate") return "LTS candidate";
    if (st == "supported") return "Supported";
    if (st == "archived") return "Archived - please update";
    if (st == "withdrawn") return "Withdrawn - please update";
    if (st == "legacy") return "Legacy";
    return st;
}

void PublishStatus(const std::string& label)
{
    if (g_core.setVersionStatus) g_core.setVersionStatus((label + InstalledFixes()).c_str());
    WritePrivateProfileStringA("Updater", "StatusVersion", NCP_UPDATER_CURRENT_VERSION, StatePath().c_str());
    WritePrivateProfileStringA("Updater", "StatusLabel", label.c_str(), StatePath().c_str());
}

void CheckForNcpUpdate(const Version& current)
{
    std::string dbText;
    if (!HttpGetString(kVersionsDbUrl, dbText, 1024 * 1024)) {
        Log("[updater] could not fetch versions.json (err=%lu) -- skipped this launch", GetLastError());
        return;
    }
    JVal db;
    JParser dbParser{ dbText.data(), dbText.data() + dbText.size() };
    const JVal* versions = nullptr;
    const JVal* latestVal = nullptr;
    if (!dbParser.Value(db) || db.type != JVal::Obj || !(versions = db.Get("versions")) || versions->type != JVal::Arr ||
        !(latestVal = db.Get("latest")) || latestVal->type != JVal::Str) {
        Log("[updater] versions.json is unreadable -- skipped this launch");
        return;
    }
    auto findEntry = [&](const Version& v) -> const JVal* {
        for (const JVal& e : versions->arr) {
            const JVal* ver = e.Get("version");
            Version ev{};
            if (ver && ver->type == JVal::Str && ParseVersion(ver->str.c_str(), ev, true) && Compare(ev, v) == 0) return &e;
        }
        return nullptr;
    };

    const std::string tag = latestVal->str;
    Version latest{};
    if (!ParseVersion(tag.c_str(), latest, true)) { Log("[updater] versions.json latest '%s' is not an x64 version", tag.c_str()); return; }

    // This version's status, shown in game.
    std::string status;
    if (!kIsReleaseBuild) status = "Dev build"; // never read a dev build as the released version it shares a number with
    else if (const JVal* mine = findEntry(current)) status = StatusLabel(*mine);
    else status = Compare(current, latest) > 0 ? "Dev build" : "Unknown version";
    PublishStatus(status);
#ifdef NCP_RELEASE_BUILD
    Log("[updater] NCP_RELEASE_BUILD_OK this build v%s: %s; latest %s", NCP_UPDATER_CURRENT_VERSION, status.c_str(), tag.c_str());
#else
    Log("[updater] this build v%s (dev build): %s; latest %s", NCP_UPDATER_CURRENT_VERSION, status.c_str(), tag.c_str());
#endif
    if (Compare(latest, current) <= 0) return;

    bool required = false;
    std::string requiredFor;
    if (const JVal* target = findEntry(latest)) {
        const JVal* update = target->Get("update");
        const JVal* ranges = target->Get("requiredFor");
        if (update && update->type == JVal::Str && update->str == "required" && ranges && ranges->type == JVal::Arr) {
            for (const JVal& r : ranges->arr) {
                if (r.type != JVal::Str) continue;
                if (!requiredFor.empty()) requiredFor += ",";
                requiredFor += r.str;
                if (InRange(r.str, current)) required = true;
            }
        }
    }
    Log("[updater] %s is %s for this version%s%s", tag.c_str(), required ? "REQUIRED" : "suggested",
        requiredFor.empty() ? "" : " (required for ", requiredFor.empty() ? "" : (requiredFor + ")").c_str());

    char skipped[64] = {};
    GetPrivateProfileStringA("Updater", "SkippedVersion", "", skipped, sizeof(skipped), StatePath().c_str());
    if (!required && _stricmp(skipped, tag.c_str()) == 0) { Log("[updater] %s was skipped by the player", tag.c_str()); return; }

    // The release itself, for the download URL and the digest GitHub computed for the asset.
    SignedAsset asset;
    if (!FindSignedAsset(tag, "MW32011NCP-" + tag + ".zip", asset)) return;
    if (!g_core.modalShow) { Log("[updater] core mod not loaded, no way to show the update prompt -- not offered"); return; }

    WaitForGameWindow();
    char headline[256];
    if (required) {
        sprintf_s(headline, "CRITICAL MW32011NCP UPDATE\n\n%s fixes a critical problem in your version (v%s), so it is downloading now.",
            tag.c_str(), NCP_UPDATER_CURRENT_VERSION);
        g_working = kToTheEnd;
    } else {
        const int answer = AskSuggested(tag.c_str(), status);
        if (answer == 0) {
            WritePrivateProfileStringA("Updater", "SkippedVersion", tag.c_str(), StatePath().c_str());
            Log("[updater] player skipped %s", tag.c_str());
            return;
        }
        if (answer < 0) return;
        sprintf_s(headline, "MW32011NCP %s", tag.c_str());
        const JVal* mine = findEntry(current);
        const JVal* line = mine ? mine->Get("status") : nullptr;
        if (line && line->type == JVal::Str && line->str == "lts") g_working = kToTheEnd | kFlagCancelable;
    }

    char text[512];
    bool ok = FetchToStaging(asset, headline);
    if (ok && !(IsX64Dll(StagedDir() + "d3d9.dll") && IsX64Dll(StagedDir() + "plugins\\mw32011ncp.dll"))) {
        Log("[updater] the release zip does not contain the expected x64 d3d9.dll and plugins\\mw32011ncp.dll -- discarded");
        ok = false;
    }
    // The security plugin only loads in secured mode with its first-party signature. An update that carries the DLL
    // without the .sig would silently switch the protection off, so refuse it.
    if (ok && FileExists(StagedDir() + "plugins\\mw32011nsp_security.dll") && !FileExists(StagedDir() + "plugins\\mw32011nsp_security.dll.sig")) {
        Log("[updater] the release zip has plugins\\mw32011nsp_security.dll but no .sig (first-party signature) -- discarded");
        ok = false;
    }
    if (ok) {
        AppendLine(ReadyMarker(), tag);
        g_updatedThisRun = true;
        ok = ApplyStaged(); // on failure the ready marker stays, and the next start finishes the install
    } else {
        RemoveTree(StagedDir());
    }

    if (ok) {
        Restart("MW32011NCP " + tag + " is installed.");
        sprintf_s(text, "MW32011NCP %s is installed.\n\nRestart the game to start using it.\n\nA / Enter to continue:", tag.c_str());
    } else if (g_putOff) {
        return; // offered again at the next start
    } else {
        sprintf_s(text, "MW32011NCP %s could not be installed.\n\nThe game is unchanged. It will try again next time, or get it from\n%s\n\nA / Enter to continue:",
            tag.c_str(), kReleasesPage);
    }
    ModalShowOrUpdate(text, 0);
}

// ---- Signed add-ons ---------------------------------------------------------------------------------------------

struct Addon {
    std::string id, name, about, tag, game;
    bool fix = false;
    std::vector<std::string> leaves;
    int revision = 0, askAgainHours = 0;
    bool emotes = false; // it is more fun with emotes: whoever takes it is asked about those, too
    int64_t until = 0;
    std::vector<std::string> ncp;
};

bool OnlyChars(const std::string& s, size_t maxLen, const char* extra)
{
    if (s.empty() || s.size() > maxLen) return false;
    for (char c : s) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || strchr(extra, c))) return false;
    }
    return true;
}

// Text for a modal: printable ASCII, cut to a length that fits.
std::string Plain(const JVal* v, size_t maxLen)
{
    std::string s;
    if (v && v->type == JVal::Str) for (char c : v->str) if (c >= ' ' && c <= '~' && s.size() < maxLen) s += c;
    return s;
}

bool ParseAddon(const JVal& v, Addon& out)
{
    const JVal *id = v.Get("id"), *tag = v.Get("tag"), *rev = v.Get("revision"), *ncp = v.Get("ncp"), *game = v.Get("game"), *until = v.Get("until");
    if (!id || id->type != JVal::Str || !tag || tag->type != JVal::Str || !rev || rev->type != JVal::Num || !ncp || ncp->type != JVal::Arr) return false;
    out.id = id->str;
    out.tag = tag->str;
    out.name = Plain(v.Get("name"), 60);
    out.about = Plain(v.Get("about"), 240);
    if (!OnlyChars(out.id, 40, "_") || !OnlyChars(out.tag, 80, "_-.") || out.tag.compare(0, 6, "addon-") != 0 || out.name.empty()) return false;
    if (out.id.compare(0, 10, "mw32011ncp") == 0 || out.id.compare(0, 10, "mw32011nsp") == 0) return false; // the mod's own parts
    if (!(rev->num >= 1 && rev->num <= 1000000)) return false;
    out.revision = static_cast<int>(rev->num);
    if (until && until->type == JVal::Num && until->num > 0 && until->num < 1e12) out.until = static_cast<int64_t>(until->num);
    if (!game || game->type != JVal::Str || !KnownGame(game->str)) return false;
    out.game = game->str;
    if (const JVal* again = v.Get("askAgainHours"); again && again->type == JVal::Num && again->num >= 1 && again->num <= 8760) out.askAgainHours = static_cast<int>(again->num);
    if (const JVal* emotes = v.Get("emotes"); emotes && emotes->type == JVal::Bool) out.emotes = emotes->num != 0;
    for (const JVal& r : ncp->arr) if (r.type == JVal::Str) out.ncp.push_back(r.str);
    if (const JVal* leaves = v.Get("leaves"); leaves && leaves->type == JVal::Arr) for (const JVal& f : leaves->arr) {
        if (f.type != JVal::Str || f.str.size() > 200 || !MayDelete(f.str) || f.str.find_first_of("*?\r\n") != std::string::npos) return false;
        out.leaves.push_back(f.str);
    }
    const JVal* kind = v.Get("kind");
    out.fix = kind && kind->type == JVal::Str && kind->str == "fix";
    if (kind && !out.fix) return false; // a kind this version does not know
    if (out.fix != IsFixId(out.id)) return false;
    if (out.fix && (!HasEnd(out.ncp) || out.revision != 1)) return false;
    for (const std::string& r : out.ncp) if (r.find(',') != std::string::npos) return false;
    return !out.ncp.empty();
}

// The staged package holds this add-on and nothing else (see the file comment).
bool AddonPackageOk(const std::string& id)
{
    std::vector<std::string> files;
    if (!ListFiles(StagedDir(), "", files)) { Log("[addons] %s: the package contains a link", id.c_str()); return false; }
    const std::string dll = "plugins\\" + id + ".dll", sig = dll + ".sig";
    bool haveDll = false, haveSig = false;
    for (const std::string& f : files) {
        if (_stricmp(f.c_str(), dll.c_str()) == 0) { haveDll = true; continue; }
        if (_stricmp(f.c_str(), sig.c_str()) == 0) { haveSig = true; continue; }
        if (_strnicmp(f.c_str(), "plugins\\", 8) != 0 || f.find('\\', 8) == std::string::npos) {
            Log("[addons] %s: the package has a file where none belongs: %s", id.c_str(), f.c_str());
            return false;
        }
    }
    HANDLE hold = INVALID_HANDLE_VALUE;
    const bool ok = haveDll && haveSig && IsX64Dll(StagedDir() + dll) && VerifyFirstPartySignature((StagedDir() + dll).c_str(), &hold);
    if (hold != INVALID_HANDLE_VALUE) CloseHandle(hold);
    if (!ok) Log("[addons] %s: the package has no signed x64 %s", id.c_str(), dll.c_str());
    return ok;
}

// The add-on's own record goes in with its files, so there is never one without the other.
bool WriteRecord(const Addon& a)
{
    std::vector<std::string> files;
    if (!ListFiles(StagedDir(), "", files)) return false;
    std::vector<std::string> more = ReadRecord(a.id, true).files; // what an earlier revision brought and this one no longer has: still ours to remove
    more.insert(more.end(), a.leaves.begin(), a.leaves.end());
    for (const std::string& was : more) {
        bool listed = false;
        for (const std::string& f : files) listed = listed || _stricmp(f.c_str(), was.c_str()) == 0;
        if (!listed) files.push_back(was);
    }
    FILE* f = nullptr;
    if (fopen_s(&f, (StagedDir() + RecordRel(a.id)).c_str(), "w") != 0 || !f) return false;
    std::string ncp;
    for (const std::string& r : a.ncp) ncp += (ncp.empty() ? "" : ",") + r;
    fprintf(f, "; Written by MW32011NCP's updater: what this add-on installed. Needed to update and to remove it.\n[Addon]\nname=%s\ngame=%s\nrevision=%d\nncp=%s\nremoveAt=%lld\n[Files]\n",
        a.name.c_str(), a.game.c_str(), a.revision, ncp.c_str(), static_cast<long long>(a.until));
    for (size_t i = 0; i < files.size(); ++i) fprintf(f, "%zu=%s\n", i, files[i].c_str());
    const bool ok = ferror(f) == 0;
    fclose(f);
    return ok;
}

std::string g_installed; // what this start brought
bool g_levelsToBuild = false; // and whether something of it is still to be made out of the player's game files

// After the last one: the game closes and opens again. With a level to build, the mod does that when it is built
// (proxy_d3d9/src/level_build_x64.cpp): it takes over as soon as this notice is gone.
void FinishAddons()
{
    if (g_installed.empty()) return;
    if (g_levelsToBuild && g_core.modalClose) {
        ModalShowOrUpdate((g_installed + "\n\nInstalled. Getting it ready...").c_str(), kFlagBusy | kFlagHold);
        Sleep(1500);
        g_core.modalClose(g_modalTag);
        return;
    }
    Restart(g_installed + " is installed.");
    ModalShowOrUpdate((g_installed + " is ready.\n\nRestart the game to use it.\n\nA / Enter to continue:").c_str(), 0);
}

// Whoever says yes to a live event can have the emotes for it, too: two packs, with their sizes. Only what is wanted is
// noted here; the emote wheel fetches it in the background (emotes/mw3/media.hpp Wanted) and goes on after a restart.
void AskAboutEmotes()
{
    const std::string state = StatePath(), config = Path("mw3ncp_config.ini"), folder = "plugins\\vi_emotes\\";
    if (!FileExists(Path("plugins\\vi_emotes.dll")) || !GetPrivateProfileIntA("Plugins", "EmotesEnabled", 1, config.c_str())) return;
    const int had = static_cast<int>(GetPrivateProfileIntA("Emotes", "Fetch", 0, state.c_str())) & 3;
    const bool small_ = (had & 1) || FileExists(Path((folder + "scripts\\lib\\vi_emotes_rdr.luau").c_str()));
    const bool large = (had & 2) || FileExists(Path((folder + "extra\\scripts\\lib\\vi_emotes_rdr_part1.luau").c_str()));
    int want = had;
    if (!small_) {
        if (AskPlayer("EMOTES: STANDARD PACK\n\nDo you want emotes for it? Over 150 of them, with their music, on a wheel.\n\n"
            "Download: 600 MB. Installed: 600 MB.\n\n"
            "A / Enter: yes, download them in the background\nB / Esc: no thanks\n\n"
            "They come from the VI Emotes project on GitHub, not from MW32011NCP. You can get them later, too: open the emote wheel.") != 1) return;
        want |= 1;
    }
    if (!large && AskPlayer("EMOTES: LARGE PACK\n\nDo you want the large pack too? More than 1,100 more emotes, with the things they hold.\n\n"
            "Download: 3.4 GB. Installed: 3.6 GB (5.5 GB of free space is needed while it downloads).\n\n"
            "A / Enter: yes, download it too\nB / Esc: no thanks\n\n"
            "It is a fan-made release by CheesyPoofs346 on GitHub, not part of MW32011NCP. It takes a while; it goes on by itself the next time you play.") == 1) want |= 2;
    if (want == had) return;
    WritePrivateProfileStringA("Emotes", "Fetch", std::to_string(want).c_str(), state.c_str());
    Log("[addons] emotes wanted: %s", want == 3 ? "both packs" : want == 1 ? "the standard pack" : "the large pack");
}

void OfferAddon(const Addon& a)
{
    const std::string state = StatePath(), skipKey = a.id + ".skipped", whenKey = a.id + ".skippedAt";
    const Record have = ReadRecord(a.id);
    if (have.known && have.revision >= a.revision && have.withdrawn < have.revision && FileExists(Path("plugins\\") + a.id + ".dll")) { Log("[addons] %s r%d is installed", a.id.c_str(), have.revision); return; }
    char when[32] = {};
    GetPrivateProfileStringA("Addons", whenKey.c_str(), "0", when, sizeof(when), state.c_str());
    const bool askAgain = a.askAgainHours && static_cast<int64_t>(time(nullptr)) >= _strtoi64(when, nullptr, 10) + a.askAgainHours * 3600ll;
    if (!askAgain && static_cast<int>(GetPrivateProfileIntA("Addons", skipKey.c_str(), 0, state.c_str())) >= a.revision) { Log("[addons] %s r%d was skipped by the player", a.id.c_str(), a.revision); return; }
    SignedAsset asset;
    if (!FindSignedAsset(a.tag, a.tag + ".zip", asset)) return;

    bool makesLevels = false; // its levels are built here, out of the player's game files: that takes tools\level_builder
    for (const std::string& f : a.leaves) makesLevels = makesLevels || _strnicmp(f.c_str(), "plugins\\levels\\", 15) == 0;
    if (makesLevels && !FileExists(Path("tools\\level_builder\\Linker.exe"))) { // (somebody who copied only part of the zip)
        Log("[addons] %s needs tools\\level_builder, which is not there -- not offered", a.id.c_str());
        WaitForGameWindow();
        ModalShowOrUpdate((a.name + " cannot be installed yet: a part of MW32011NCP is missing (the folder tools\\level_builder).\n\nDownload MW32011NCP again from\n" + std::string(kReleasesPage) +
            "\nand copy everything in the zip into the game's folder.\n\nA / Enter to continue:").c_str(), 0);
        return;
    }

    WaitForGameWindow();
    const std::string title = a.fix ? "MW32011NCP FIX " + Upper(a.id) + ": " + a.name : a.name;
    char text[1024];
    sprintf_s(text, "%s\n\n%s\n\nA %llu MB download from the makers of MW32011NCP.%s\n\n"
        "A / Enter: download it (you wait here until it is ready)\n"
        "B / Esc: %s", title.c_str(), a.about.c_str(), (asset.size + 1024 * 1024 - 1) / (1024 * 1024),
        a.fix ? "\nIt goes away by itself once a newer version has it built in." : "", a.askAgainHours ? "not now" : "no thanks");
    const int answer = AskPlayer(text);
    char rev[16];
    sprintf_s(rev, "%d", a.revision);
    if (answer == 0) {
        WritePrivateProfileStringA("Addons", skipKey.c_str(), rev, state.c_str());
        WritePrivateProfileStringA("Addons", whenKey.c_str(), std::to_string(static_cast<long long>(time(nullptr))).c_str(), state.c_str());
        Log("[addons] player skipped %s r%d", a.id.c_str(), a.revision);
    }
    if (answer != 1) return;
    if (a.emotes) AskAboutEmotes();

    g_working = kToTheEnd;
    bool ok = FetchToStaging(asset, title.c_str()) && AddonPackageOk(a.id) && WriteRecord(a);
    if (ok) {
        std::vector<std::string> files;
        ListFiles(StagedDir(), "", files);
        for (const std::string& f : files) g_levelsToBuild = g_levelsToBuild || EndsWithI(f, "\\level.recipe");
        AppendLine(ReadyMarker(), a.tag); // if the install is interrupted, the next start finishes it
        ok = ApplyStaged();
    } else {
        RemoveTree(StagedDir());
    }
    Log("[addons] %s r%d %s", a.id.c_str(), a.revision, ok ? "installed" : "NOT installed");
    if (ok) { g_installed += (g_installed.empty() ? "" : ", ") + title; return; } // FinishAddons goes on from here
    if (g_putOff) { if (g_core.modalClose) g_core.modalClose(g_modalTag); return; } // offered again at the next start
    sprintf_s(text, "%s could not be installed.\n\n%sYour game still works as before. It will be offered again next time.\n\nA / Enter to continue:", title.c_str(), g_whyNot.c_str());
    ModalShowOrUpdate(text, 0);
}

// "remove" in addons.json. The plugin is running, so it is only marked here; the next start deletes it before loading.
void TakeBack(const JVal& list)
{
    const JVal* remove = list.Get("remove");
    if (!remove || remove->type != JVal::Arr) return;
    for (const JVal& v : remove->arr) {
        const JVal *id = v.Get("id"), *upTo = v.Get("upTo");
        if (!id || id->type != JVal::Str || !OnlyChars(id->str, 40, "_") || !upTo || upTo->type != JVal::Num) continue;
        const Record r = ReadRecord(id->str);
        if (!r.known || r.revision > upTo->num || r.withdrawn >= r.revision) continue;
        WritePrivateProfileStringA("Addon", "withdrawn", std::to_string(r.revision).c_str(), Path(RecordRel(id->str).c_str()).c_str());
        Log("[addons] %s r%d has been taken back; it is removed at the next start", id->str.c_str(), r.revision);
        const std::string name = RecordValue(Path(RecordRel(id->str).c_str()), "Addon", "name");
        WaitForGameWindow();
        char text[512];
        sprintf_s(text, "%s has been taken back by the makers of MW32011NCP because of a problem.\n\nRestart the game: it is removed then.\n\nA / Enter to continue:", name.empty() ? id->str.c_str() : name.c_str());
        ModalShowOrUpdate(text, 0);
    }
}

void CheckForAddons(const Version& current)
{
    std::string listText;
    if (!HttpGetString(kAddonsUrl, listText, 256 * 1024)) { Log("[addons] no add-on list"); return; }
    JVal list;
    JParser parser{ listText.data(), listText.data() + listText.size() };
    const JVal* addons = nullptr;
    if (!parser.Value(list) || list.type != JVal::Obj || !(addons = list.Get("addons")) || addons->type != JVal::Arr) {
        Log("[addons] addons.json is unreadable -- skipped this launch");
        return;
    }
    TakeBack(list);
    for (const bool fixes : { true, false }) for (const JVal& v : addons->arr) {
        // An install that could not finish waits in the staging area for the next start: leave it alone.
        if (FileExists(ReadyMarker())) { Log("[addons] an install is waiting for a restart -- nothing else is offered"); return; }
        Addon a;
        if (!ParseAddon(v, a)) { if (fixes) Log("[addons] unreadable entry in addons.json -- ignored"); continue; }
        if (a.fix != fixes) continue; // fixes first
        if (a.until && static_cast<int64_t>(time(nullptr)) >= a.until) continue;
        if (!RunningGameIs(a.game)) { Log("[addons] %s is for the other game", a.id.c_str()); continue; }
        if (!FitsAny(a.ncp, current)) { Log("[addons] %s is not for this NCP version", a.id.c_str()); continue; }
        if (!g_core.modalShow) { Log("[addons] core mod not loaded, no way to ask the player -- not offered"); return; }
        OfferAddon(a);
    }
}

DWORD WINAPI UpdateThreadProc(LPVOID)
{
    Version current{};
    if (!ParseVersion(NCP_UPDATER_CURRENT_VERSION, current, true)) return 0;
    g_modalTag = kModalTag;
    CheckForNcpUpdate(current);
    if (g_updatedThisRun) { Log("[addons] another NCP version starts next time -- add-ons are looked at then"); return 0; }
    g_modalTag = kAddonModalTag;
    CheckForAddons(current);
    FinishAddons();
    return 0;
}

} // namespace

namespace {
DWORD WINAPI StartWatchProc(LPVOID)
{
    const DWORD began = GetTickCount();
    if (g_leaveAddonsOut && g_core.modalShow && !InstalledIds().empty()) {
        WaitForGameWindow();
        g_core.modalShow(kStartModalTag, "The game closed unexpectedly the last two times it started.\n\nTo be safe, MW32011NCP's add-ons are left out this time. "
            "They are back the next time you start the game.\n\nA / Enter to continue:", 0);
    }
    const DWORD spent = GetTickCount() - began;
    if (spent < kStartIsOverMs) Sleep(kStartIsOverMs - spent);
    StartEndedNormally();
    return 0;
}
} // namespace

void PrepareAddons()
{
    Version current{};
    ParseVersion(NCP_UPDATER_CURRENT_VERSION, current, true);
    const int64_t now = static_cast<int64_t>(time(nullptr));
    for (const std::string& id : InstalledIds()) {
        const Record r = ReadRecord(id);
        if (!r.known) continue;
        if (r.withdrawn >= r.revision) RemoveAddon(id, "taken back");
        else if (r.removeAt && now >= r.removeAt) RemoveAddon(id, "it has expired");
        else if (IsFixId(id) && !FitsAny(r.ncp, current)) RemoveAddon(id, "a fix for another NCP version; this one has it built in");
    }
    const int unfinished = GetPrivateProfileIntA("Addons", "UnfinishedStarts", 0, StatePath().c_str());
    g_leaveAddonsOut = unfinished >= 2;
    WritePrivateProfileStringA("Addons", "UnfinishedStarts", g_leaveAddonsOut ? "0" : std::to_string(unfinished + 1).c_str(), StatePath().c_str());
    if (g_leaveAddonsOut) Log("[addons] the last two starts ended early -- add-ons stay out of this one");
    HANDLE t = CreateThread(nullptr, 0, &StartWatchProc, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
}

void StartEndedNormally()
{
    static LONG once = 0;
    if (InterlockedExchange(&once, 1) == 0) WritePrivateProfileStringA("Addons", "UnfinishedStarts", "0", StatePath().c_str());
}

bool AddonMayLoad(const char* fileName)
{
    std::string id = fileName;
    if (EndsWithI(id, ".dll")) id.resize(id.size() - 4);
    if (g_leaveAddonsOut) { Log("[addons] %s left out of this start", id.c_str()); return false; }
    const Record r = ReadRecord(id);
    Version current{};
    ParseVersion(NCP_UPDATER_CURRENT_VERSION, current, true);
    if (!r.known) {
        if (IsFixId(id)) { Log("[addons] %s has no install record, so there is no telling which version it is for -- not loaded", id.c_str()); return false; }
        return true; // put there by hand
    }
    if (!RunningGameIs(r.game)) { Log("[addons] %s is for the other game -- not loaded", id.c_str()); return false; }
    if (r.withdrawn >= r.revision) { Log("[addons] %s has been taken back -- not loaded", id.c_str()); return false; }
    if (r.removeAt && static_cast<int64_t>(time(nullptr)) >= r.removeAt) { Log("[addons] %s has expired -- not loaded", id.c_str()); return false; }
    if (!FitsAny(r.ncp, current)) { Log("[addons] %s r%d is not for this NCP version -- not loaded", id.c_str(), r.revision); return false; }
    return true;
}

void PublishCachedVersionStatus()
{
    char ver[64] = {}, label[64] = {};
    GetPrivateProfileStringA("Updater", "StatusVersion", "", ver, sizeof(ver), StatePath().c_str());
    GetPrivateProfileStringA("Updater", "StatusLabel", "", label, sizeof(label), StatePath().c_str());
    if (label[0] && _stricmp(ver, NCP_UPDATER_CURRENT_VERSION) == 0 && g_core.setVersionStatus) g_core.setVersionStatus((label + InstalledFixes()).c_str());
}

void FinishPendingUpdateWork()
{
    if (FileExists(ReadyMarker())) {
        Log("[updater] finishing an interrupted update install");
        ApplyStaged();
    }
    // Delete what a finished update renamed aside. Anything still locked stays listed for the next start.
    FILE* f = nullptr;
    if (fopen_s(&f, OldFilesList().c_str(), "r") != 0 || !f) return;
    std::vector<std::string> remaining;
    char line[MAX_PATH * 2];
    while (fgets(line, sizeof(line), f)) {
        std::string p(line);
        while (!p.empty() && (p.back() == '\n' || p.back() == '\r')) p.pop_back();
        // Only ever files this updater created: inside the game folder, ending .ncp-old.
        if (p.empty() || !EndsWithI(p, ".ncp-old") || _strnicmp(p.c_str(), GameDir(), strlen(GameDir())) != 0) continue;
        if (FileExists(p) && !DeleteFileA(p.c_str())) remaining.push_back(p);
    }
    fclose(f);
    DeleteFileA(OldFilesList().c_str());
    for (const std::string& p : remaining) AppendLine(OldFilesList(), p);
    if (remaining.empty() && !FileExists(ReadyMarker())) RemoveDirectoryA(UpdateDir().c_str());
}

void StartUpdateChecker()
{
    char configPath[MAX_PATH];
    sprintf_s(configPath, "%smw3ncp_config.ini", GameDir());
    if (GetPrivateProfileIntA("General", "CheckForUpdates", 1, configPath) == 0) {
        Log("[updater] off ([General] CheckForUpdates=0)");
        return;
    }
    HANDLE t = CreateThread(nullptr, 0, &UpdateThreadProc, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
}

} // namespace ncp_loader
