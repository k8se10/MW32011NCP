// Where the emotes come from. The plugin ships none: they are downloaded from the latest VI Emotes release when the
// player asks, or imported from a release zip (or its unpacked "scripts" folder) the player puts in
// <game>\plugins\vi_emotes\. Only the emote data is ever unpacked, never the release's own plugin or scripts.
//
// The optional extra emotes are a separate release by somebody else, kept apart in the "extra" folder there.
#pragma once
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

namespace media {

struct Emote {
    std::string id, label;
    bool loops = true, move = false, isNew = false, experimental = false;
    bool extra = false;   // from the extra pack
    bool anyWay = false;  // walks in every direction, not only forward
    std::string movePose; // the clip for walking
    float moveSpeed = 0; // metres per second
};

enum State { kIdle, kWorking, kDone, kFailed };
inline std::atomic<int> g_state{kIdle};
inline std::atomic<int> g_percent{0};
inline std::atomic<bool> g_cancel{false};
inline char g_message[256] = ""; // written by the worker before it changes g_state
inline std::atomic<bool> g_hold{false}; // the extra emotes wait: somebody plays with others just now, and the line is theirs

inline std::wstring Root() // <game>\plugins\vi_emotes
{
    static const std::wstring root = [] {
        HMODULE self = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&g_state), &self);
        wchar_t path[MAX_PATH] = L"";
        GetModuleFileNameW(self, path, MAX_PATH);
        std::wstring p = path;
        return p.substr(0, p.find_last_of(L'\\') + 1) + L"vi_emotes";
    }();
    return root;
}
inline std::wstring Data() { return Root() + L"\\scripts\\vi_emotes"; }
inline std::wstring Wide(const std::string& s) { return std::wstring(s.begin(), s.end()); } // ids are ASCII
inline std::wstring Extra() { return Root() + L"\\extra"; }
inline std::wstring DataOf(const Emote& e) { return e.extra ? Extra() + L"\\scripts\\vi_emotes" : Data(); }
inline std::wstring Pose(const Emote& e) { return DataOf(e) + L"\\poses\\" + Wide(e.id) + L".vian"; }
inline std::wstring MovePose(const Emote& e) { return DataOf(e) + L"\\poses\\" + Wide(e.movePose) + L".vian"; }
inline std::wstring EmoteFile(const Emote& e, const wchar_t* name) { return DataOf(e) + L"\\rdr\\" + Wide(e.id) + L"\\" + name; }
inline bool Exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

inline bool ReadFileTo(const std::wstring& path, std::vector<char>& out)
{
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") || !f) return false;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    out.resize(n > 0 ? n : 0);
    const bool ok = n > 0 && fread(out.data(), 1, n, f) == static_cast<size_t>(n);
    fclose(f);
    return ok;
}

constexpr size_t kLongestId = 71; // coop::kMaxId
inline bool SafeId(const std::string& id) // it becomes part of a path
{
    bool safe = !id.empty() && id.size() <= kLongestId;
    for (char c : id) safe = safe && ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_');
    return safe;
}

// Whether this version can read a clip (vian_clip.hpp: formats 2 to 4). The newest VI Emotes release is taken as it comes, and
// its 2.0 brought a new format: 120 of 157 emotes stood in the wheel and did nothing. What cannot be read is left out instead.
inline std::atomic<int> g_unreadable{0};
inline bool Readable(const std::wstring& pose)
{
    unsigned head[2] = {};
    FILE* f = nullptr;
    if (_wfopen_s(&f, pose.c_str(), L"rb") != 0 || !f) return false;
    const bool whole = fread(head, 4, 2, f) == 2;
    fclose(f);
    return whole && head[0] == 0x4E414956 /* VIAN */ && head[1] >= 2 && head[1] <= 4;
}

// A release's own emote list: one "{ id = "...", label = "...", move = true, ... }" line per emote.
inline void ReadCatalog(const std::wstring& file, bool extra, std::vector<Emote>& list)
{
    std::vector<char> text;
    if (!ReadFileTo(file, text)) return;
    const std::string all(text.begin(), text.end());
    for (size_t at = 0; at < all.size();) {
        size_t end = all.find('\n', at);
        if (end == std::string::npos) end = all.size();
        const std::string line = all.substr(at, end - at);
        at = end + 1;
        auto field = [&](const char* key) -> std::string {
            const std::string k = std::string(" ") + key + " = ";
            size_t p = line.find(k);
            if (p == std::string::npos) return "";
            p += k.size();
            if (p >= line.size()) return "";
            if (line[p] != '"') return line.substr(p, line.find_first_of(", }", p) - p);
            std::string s;
            for (++p; p < line.size() && line[p] != '"'; ++p) {
                if (line[p] == '\\' && p + 1 < line.size()) ++p;
                s += line[p];
            }
            return s;
        };
        Emote e;
        e.extra = extra;
        e.id = field("id");
        if (!SafeId(e.id) || !Exists(Pose(e))) continue;
        if (!extra && !Readable(Pose(e))) { ++g_unreadable; continue; } // (the extra pack is a fixed version)
        e.label = field("label");
        e.loops = field("loops") != "false";
        e.movePose = field("move_pose");
        if (e.movePose.empty()) e.movePose = e.id + "_move";
        e.move = field("move") == "true" && SafeId(e.movePose) && Exists(MovePose(e));
        e.anyWay = field("forward_only") == "false";
        e.moveSpeed = static_cast<float>(atof(field("move_speed").c_str()));
        e.isNew = field("is_new") == "true";
        e.experimental = field("is_experimental") == "true";
        list.push_back(e);
    }
}

// The character an emote is filed under when browsing the extra ones: A to Z, or # for the rest.
inline char Letter(const Emote& e)
{
    for (char c : e.label) {
        if (c >= 'a' && c <= 'z') return static_cast<char>(c - 32);
        if (c >= 'A' && c <= 'Z') return c;
        if (c >= '0' && c <= '9') break;
    }
    return '#';
}

inline std::wstring ExtraList(int part) { return Extra() + L"\\scripts\\lib\\vi_emotes_rdr_part" + std::to_wstring(part) + L".luau"; }
inline bool HaveExtra() { return Exists(ExtraList(1)); }

// The standard emotes in their own order, then the extra ones by name. The extra pack repeats most standard emotes.
inline std::vector<Emote> LoadCatalog(bool withExtra)
{
    std::vector<Emote> list, more;
    g_unreadable = 0;
    ReadCatalog(Root() + L"\\scripts\\lib\\vi_emotes_rdr.luau", false, list);
    for (int part = 1; withExtra && part <= 9; ++part) ReadCatalog(ExtraList(part), true, more);
    const auto byId = [](const Emote& a, const Emote& b) { return a.id < b.id; };
    std::vector<Emote> known = list;
    std::sort(known.begin(), known.end(), byId);
    more.erase(std::remove_if(more.begin(), more.end(), [&](const Emote& e) { return std::binary_search(known.begin(), known.end(), e, byId); }), more.end());
    std::stable_sort(more.begin(), more.end(), [](const Emote& a, const Emote& b) {
        const char x = Letter(a), y = Letter(b);
        return x != y ? x < y : _stricmp(a.label.c_str(), b.label.c_str()) < 0;
    });
    list.insert(list.end(), more.begin(), more.end());
    return list;
}

namespace detail {

struct Http {
    HINTERNET session = nullptr, connect = nullptr, request = nullptr;
    ~Http()
    {
        if (request) WinHttpCloseHandle(request);
        if (connect) WinHttpCloseHandle(connect);
        if (session) WinHttpCloseHandle(session);
    }
    bool Get(const std::wstring& url, unsigned long long from = 0) // from: skip what we already have
    {
        wchar_t host[256] = L"", path[2048] = L"";
        URL_COMPONENTS u = { sizeof(u) };
        u.lpszHostName = host; u.dwHostNameLength = 256;
        u.lpszUrlPath = path; u.dwUrlPathLength = 2048;
        if (!WinHttpCrackUrl(url.c_str(), 0, 0, &u) || u.nScheme != INTERNET_SCHEME_HTTPS) return false;
        session = WinHttpOpen(L"ncp-plugin", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
        if (!session) return false;
        WinHttpSetTimeouts(session, 10000, 10000, 15000, 30000);
        connect = WinHttpConnect(session, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
        request = connect ? WinHttpOpenRequest(connect, L"GET", path, nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE) : nullptr;
        const std::wstring range = from ? L"Range: bytes=" + std::to_wstring(from) + L"-" : L"";
        if (!request || !WinHttpSendRequest(request, from ? range.c_str() : nullptr, from ? static_cast<DWORD>(-1) : 0, nullptr, 0, 0, 0) || !WinHttpReceiveResponse(request, nullptr)) return false;
        DWORD status = 0, size = sizeof(status);
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &size, nullptr);
        return status == (from ? 206u : 200u);
    }
};

struct Sha256 {
    BCRYPT_HASH_HANDLE h = nullptr;
    Sha256() { BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &h, nullptr, 0, nullptr, 0, 0); }
    ~Sha256() { if (h) BCryptDestroyHash(h); }
    void Add(const void* p, DWORD n) { if (h) BCryptHashData(h, static_cast<PUCHAR>(const_cast<void*>(p)), n, 0); }
    std::string Hex()
    {
        unsigned char d[32];
        std::string s;
        if (!h || BCryptFinishHash(h, d, 32, 0) != 0) return s;
        char t[3];
        for (unsigned char b : d) { sprintf_s(t, "%02x", b); s += t; }
        return s;
    }
};

enum Kind { kStandard, kExtra, kExtraProps };
inline bool Unpack(const std::wstring& zip, Kind kind)
{
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    const bool extra = kind != kStandard;
    // Windows' own bsdtar reads zips and refuses paths that leave the target folder.
    if (extra) CreateDirectoryW(Extra().c_str(), nullptr);
    std::wstring cmd = L"\"" + std::wstring(sys) + L"\\tar.exe\" -xf \"" + zip + L"\" -C \"" + (extra ? Extra() : Root()) +
                       (kind == kExtraProps ? L"\" scripts/vi_emotes/poses scripts/vi_emotes/rdr \"scripts/lib/vi_emotes_rdr*.luau\" scripts/lib/vi_emotes_prop_catalog.luau"
                                              L" \"scripts/lib/vi_prop_*.luau\" \"mods/stream/vi-emotes-props/addon/*.zdr\" \"mods/stream/vi-emotes-props/addon/*.zcd\""
                        : extra ? L"\" scripts/vi_emotes/poses scripts/vi_emotes/rdr \"scripts/lib/vi_emotes_rdr*.luau\""
                              : L"\" scripts/vi_emotes scripts/lib/vi_emotes_rdr.luau");
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, nullptr, nullptr, &si, &pi)) return false;
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code == 0 && (extra ? HaveExtra() : !LoadCatalog(false).empty());
}

inline void Finish(State s, const char* text)
{
    strncpy_s(g_message, text, _TRUNCATE);
    g_state = s;
}

inline std::wstring DownloadFile() { return Root() + L"\\download.tmp"; }

inline bool RoomFor(unsigned long long bytes)
{
    ULARGE_INTEGER space = {};
    if (!GetDiskFreeSpaceExW(Root().c_str(), &space, nullptr, nullptr) || space.QuadPart >= bytes) return true;
    Finish(kFailed, "Not enough free disk space for the emotes.");
    return false;
}

struct Package { const char *url, *sha256; unsigned long long size; Kind kind; }; // sha256: "" when GitHub gave none

// Which package the begun download belongs to, in a file beside it.
inline std::wstring DownloadOf() { return Root() + L"\\download.of"; }
inline std::string KeyOf(const Package& p) { return std::string(p.sha256[0] ? p.sha256 : p.url) + " " + std::to_string(p.size); }
inline void DropDownload() { DeleteFileW(DownloadFile().c_str()); DeleteFileW(DownloadOf().c_str()); }

// Downloads to DownloadFile() and checks it, carrying on after a dropped connection, and where it stopped when the game
// was closed meanwhile. Says why itself when it fails. before, all: bytes of the whole job, for the percentage.
inline bool Fetch(const Package& p, unsigned long long before, unsigned long long all)
{
    FILE* f = nullptr;
    Sha256 hash;
    std::vector<char> buf(1 << 18), of;
    unsigned long long total = 0;
    bool saved = true;
    const std::string key = KeyOf(p);
    if (ReadFileTo(DownloadOf(), of) && std::string(of.begin(), of.end()) == key && !_wfopen_s(&f, DownloadFile().c_str(), L"r+b") && f) {
        size_t n = 0;
        while (!g_cancel && total <= p.size && (n = fread(buf.data(), 1, buf.size(), f)) > 0) { hash.Add(buf.data(), static_cast<DWORD>(n)); total += n; }
        if (total > p.size) { fclose(f); DropDownload(); Finish(kFailed, "The emote download was incomplete or damaged. Try again."); return false; }
        if (!g_cancel) _fseeki64(f, 0, SEEK_END); // (reading and writing in turn wants this in between)
        g_percent = static_cast<int>((before + total) * 100 / all);
    } else {
        FILE* k = nullptr;
        if (!_wfopen_s(&k, DownloadOf().c_str(), L"wb") && k) { fwrite(key.data(), 1, key.size(), k); fclose(k); }
        if (_wfopen_s(&f, DownloadFile().c_str(), L"wb") || !f) { Finish(kFailed, "The emote download could not be saved."); return false; }
    }
    const auto held = [&p] { return g_hold && p.kind != kStandard && !g_cancel; };
    for (int failures = 0; saved && !g_cancel && total < p.size && failures < 5;) {
        if (failures) Sleep(2000);
        while (held()) Sleep(500);
        const unsigned long long start = total;
        Http http;
        DWORD got = 0;
        if (http.Get(Wide(p.url), total))
            while (saved && !g_cancel && !held() && total < p.size && WinHttpReadData(http.request, buf.data(), static_cast<DWORD>(buf.size()), &got) && got) {
                saved = fwrite(buf.data(), 1, got, f) == got;
                hash.Add(buf.data(), got);
                total += got;
                g_percent = static_cast<int>((before + total) * 100 / all);
            }
        failures = total > start ? 1 : failures + 1;
    }
    saved = fclose(f) == 0 && saved;
    if (saved && total == p.size && (!p.sha256[0] || hash.Hex() == p.sha256)) return true;
    const bool part = saved && total < p.size; // what is there is good, and the next try goes on from it
    if (!part) DropDownload();
    Finish(kFailed, g_cancel ? "Emote download stopped." : part ? "The emote download was interrupted. It goes on later." : "The emote download was incomplete or damaged. Try again.");
    return false;
}

inline void Download()
{
    std::string json;
    {
        Http http;
        if (!http.Get(L"https://api.github.com/repos/skicarver522/VI-Emotes/releases/latest")) return Finish(kFailed, "Could not reach GitHub to find the latest VI Emotes release.");
        char buf[8192];
        DWORD got = 0;
        while (WinHttpReadData(http.request, buf, sizeof(buf), &got) && got && json.size() < (2u << 20)) json.append(buf, got);
    }
    // The full package is the biggest zip: a release can also carry small hotfix zips without the emotes in them.
    const std::string prefix = "https://github.com/skicarver522/VI-Emotes/releases/download/";
    std::string url, digest;
    unsigned long long size = 0;
    for (size_t p = 0; (p = json.find("\"browser_download_url\"", p)) != std::string::npos; ++p) {
        const size_t a = json.find('"', json.find(':', p) + 1);
        const std::string u = json.substr(a + 1, json.find('"', a + 1) - a - 1);
        const size_t s = json.rfind("\"size\"", p), d = json.rfind("\"digest\"", p);
        if (u.compare(0, prefix.size(), prefix) || u.size() < 4 || u.substr(u.size() - 4) != ".zip" || s == std::string::npos) continue;
        const unsigned long long n = strtoull(json.c_str() + json.find(':', s) + 1, nullptr, 10);
        if (n <= size) continue;
        size = n;
        url = u;
        digest.clear();
        const size_t h = d == std::string::npos || d < s ? std::string::npos : json.find("sha256:", d);
        if (h != std::string::npos && h < p) digest = json.substr(h + 7, 64);
    }
    if (url.empty() || size > (4ull << 30)) return Finish(kFailed, "The latest VI Emotes release has no zip to download.");
    if (!RoomFor(size * 5 / 2)) return;
    if (!Fetch({ url.c_str(), digest.c_str(), size, kStandard }, 0, size)) return;
    const bool ok = Unpack(DownloadFile(), kStandard);
    DropDownload();
    Finish(ok ? kDone : kFailed, ok ? "Emotes installed." : "The downloaded emotes could not be unpacked.");
}

// The extra emotes, the later fix for their fingers, and their props with the poses made to go with them. Fixed versions, so what is installed is what was checked.
constexpr Package kExtraPacks[] = {
    { "https://github.com/CheesyPoofs346/VI-Emotes/releases/download/fortnite-full-1.2.0/VI-Emotes-ALL-Fortnite-Emotes-Full.zip",
      "91cba734a995c31cb71c51eb5a67232532c4b2a8ac947c87a79dc029f6333d07", 1871371730ull, kExtra },
    { "https://github.com/CheesyPoofs346/VI-Emotes/releases/download/fortnite-fingers-1.3.1/VI-Emotes-Finger-Fix-1.3.1.zip",
      "bfd3698691a9b31c13ee6fe0dbc910175bbacc2f0a6649b5abb16ee019375ec4", 492167671ull, kExtra },
    { "https://github.com/CheesyPoofs346/VI-Emotes/releases/download/fortnite-props-1.4.0/VI-Emotes-Props-Update-1.4.0.zip",
      "83e5f481ef5390a4ad34df891b781c07959764cd906e02a30fc957791e25867d", 1028834151ull, kExtraProps },
};
inline std::wstring ExtraDone(const Package& p) { return Extra() + L"\\" + Wide(std::string(p.sha256, 12)) + L".done"; }
inline void MarkDone(const Package& p)
{
    FILE* f = nullptr;
    if (!_wfopen_s(&f, ExtraDone(p).c_str(), L"wb") && f) fclose(f);
}
inline std::atomic<bool> g_wantProps{true};
inline bool Wanted(const Package& p) { return (p.kind != kExtraProps || g_wantProps) && !(HaveExtra() && Exists(ExtraDone(p))); }
inline bool ExtraComplete()
{
    for (const Package& p : kExtraPacks) if (Wanted(p)) return false;
    return true;
}

inline void DownloadExtra()
{
    unsigned long long total = 0, before = 0;
    for (const Package& p : kExtraPacks) if (Wanted(p)) total += p.size;
    if (!total) return Finish(kDone, "Extra emotes installed.");
    if (!RoomFor(total + (2ull << 30))) return; // the zip and what comes out of it
    for (const Package& p : kExtraPacks) {
        if (!Wanted(p)) continue;
        if (!Fetch(p, before, total)) return;
        const bool ok = Unpack(DownloadFile(), p.kind);
        DropDownload();
        if (!ok) return Finish(kFailed, "The extra emotes could not be unpacked.");
        MarkDone(p);
        before += p.size;
    }
    Finish(kDone, "Extra emotes installed.");
}

// Which release a zip is, from the file list at its end.
inline Kind KindOf(const std::wstring& path)
{
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") || !f) return kStandard;
    _fseeki64(f, 0, SEEK_END);
    const long long size = _ftelli64(f), tail = std::min(size, 4ll << 20);
    _fseeki64(f, size - tail, SEEK_SET);
    std::string end(static_cast<size_t>(tail), 0);
    end.resize(fread(&end[0], 1, end.size(), f));
    fclose(f);
    return end.find("mods/stream/vi-emotes-props/addon/") != std::string::npos ? kExtraProps : end.find("scripts/vi_emotes/poses/fn_") != std::string::npos ? kExtra : kStandard;
}

} // namespace detail

inline bool Begin()
{
    int s = g_state;
    if (s == kWorking || !g_state.compare_exchange_strong(s, kWorking)) return false;
    g_percent = 0;
    CreateDirectoryW(Root().c_str(), nullptr);
    return true;
}
inline void StartDownload(bool extra)
{
    if (Begin()) std::thread(extra ? detail::DownloadExtra : detail::Download).detach();
}

// What the player has said yes to and does not have yet: it is fetched one after the other, and gone on with at the next
// start of the game. NCP's loader writes the same note when a live event is installed (update_checker.cpp AskAboutEmotes).
enum Want { kWantStandard = 1, kWantExtra = 2 };
inline std::wstring StateFile() { return Root().substr(0, Root().find_last_of(L'\\')) + L"\\..\\mw3ncp_state.ini"; }
inline int Wanted() { return static_cast<int>(GetPrivateProfileIntW(L"Emotes", L"Fetch", 0, StateFile().c_str())) & 3; }
inline void SetWanted(int what) { WritePrivateProfileStringW(L"Emotes", L"Fetch", what ? std::to_wstring(what).c_str() : nullptr, StateFile().c_str()); }
inline bool HaveStandard() { return Exists(Root() + L"\\scripts\\lib\\vi_emotes_rdr.luau") && Exists(Data() + L"\\poses"); }

// Unpacks the zips the player put in the folder. Returns false when there are none (or they were already imported).
inline bool StartImport(bool again)
{
    struct Zip { unsigned long long size; std::wstring name; };
    std::vector<Zip> zips;
    std::string stamp;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((Root() + L"\\*.zip").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    do {
        zips.push_back({ static_cast<unsigned long long>(fd.nFileSizeHigh) << 32 | fd.nFileSizeLow, fd.cFileName });
        char one[96];
        sprintf_s(one, "%llu %lu %lu\n", zips.back().size, fd.ftLastWriteTime.dwHighDateTime, fd.ftLastWriteTime.dwLowDateTime);
        stamp += one;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    const std::wstring stampFile = Root() + L"\\imported.txt";
    std::vector<char> old;
    if (!again && ReadFileTo(stampFile, old) && std::string(old.begin(), old.end()) == stamp) return false;
    if (!Begin()) return false;
    // Biggest first: of the standard releases only that one is complete, and the extra pack's fixes go over its full zip,
    // the props with their own poses last.
    std::sort(zips.begin(), zips.end(), [](const Zip& a, const Zip& b) {
        const bool x = a.size == detail::kExtraPacks[2].size, y = b.size == detail::kExtraPacks[2].size;
        return x != y ? y : a.size > b.size;
    });
    std::thread([zips, stampFile, stamp] {
        bool standard = false, ok = true;
        for (const Zip& z : zips) {
            const std::wstring path = Root() + L"\\" + z.name;
            const detail::Kind kind = detail::KindOf(path);
            const bool extra = kind != detail::kStandard;
            if (!extra && standard) continue;
            standard |= !extra;
            const bool done = detail::Unpack(path, kind);
            for (const detail::Package& p : detail::kExtraPacks) if (done && extra && z.size == p.size) detail::MarkDone(p);
            ok = done && ok;
        }
        FILE* f = nullptr;
        if (ok && !_wfopen_s(&f, stampFile.c_str(), L"wb") && f) { fwrite(stamp.data(), 1, stamp.size(), f); fclose(f); }
        detail::Finish(ok ? kDone : kFailed, ok ? "Emotes imported." : "A zip in plugins\\vi_emotes is not a full emote release.");
    }).detach();
    return true;
}

} // namespace media
