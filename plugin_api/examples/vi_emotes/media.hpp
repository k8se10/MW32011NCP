// Where the emotes come from. The plugin ships none: they are downloaded from the latest VI Emotes release when the
// player asks, or imported from a release zip (or its unpacked "scripts" folder) the player puts in
// <game>\plugins\vi_emotes\. Only the emote data is ever unpacked, never the release's own plugin or scripts.
#pragma once
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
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
    float moveSpeed = 0; // metres per second
};

enum State { kIdle, kWorking, kDone, kFailed };
inline std::atomic<int> g_state{kIdle};
inline std::atomic<int> g_percent{0};
inline std::atomic<bool> g_cancel{false};
inline char g_message[256] = ""; // written by the worker before it changes g_state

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
inline std::wstring Pose(const std::string& id) { return Data() + L"\\poses\\" + Wide(id) + L".vian"; }
inline std::wstring EmoteFile(const std::string& id, const wchar_t* name) { return Data() + L"\\rdr\\" + Wide(id) + L"\\" + name; }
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

// The release's own emote list: one "{ id = "...", label = "...", move = true, ... }" line per emote.
inline std::vector<Emote> LoadCatalog()
{
    std::vector<Emote> list;
    std::vector<char> text;
    if (!ReadFileTo(Root() + L"\\scripts\\lib\\vi_emotes_rdr.luau", text)) return list;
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
            if (line[p] == '"') return line.substr(p + 1, line.find('"', p + 1) - p - 1);
            return line.substr(p, line.find_first_of(", }", p) - p);
        };
        Emote e;
        e.id = field("id");
        bool safe = !e.id.empty() && e.id.size() < 64; // it becomes part of a path
        for (char c : e.id) safe = safe && ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_');
        if (!safe || !Exists(Pose(e.id))) continue;
        e.label = field("label");
        e.loops = field("loops") != "false";
        e.move = field("move") == "true" && Exists(Pose(e.id + "_move"));
        e.moveSpeed = static_cast<float>(atof(field("move_speed").c_str()));
        e.isNew = field("is_new") == "true";
        e.experimental = field("is_experimental") == "true";
        list.push_back(e);
    }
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
    bool Get(const std::wstring& url)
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
        if (!request || !WinHttpSendRequest(request, nullptr, 0, nullptr, 0, 0, 0) || !WinHttpReceiveResponse(request, nullptr)) return false;
        DWORD status = 0, size = sizeof(status);
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &size, nullptr);
        return status == 200;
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

inline bool Unpack(const std::wstring& zip)
{
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    // Windows' own bsdtar reads zips and refuses paths that leave the target folder.
    std::wstring cmd = L"\"" + std::wstring(sys) + L"\\tar.exe\" -xf \"" + zip + L"\" -C \"" + Root() +
                       L"\" scripts/vi_emotes scripts/lib/vi_emotes_rdr.luau";
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, nullptr, nullptr, &si, &pi)) return false;
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code == 0 && !LoadCatalog().empty();
}

inline void Finish(State s, const char* text)
{
    strncpy_s(g_message, text, _TRUNCATE);
    g_state = s;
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
    ULARGE_INTEGER space = {};
    if (GetDiskFreeSpaceExW(Root().c_str(), &space, nullptr, nullptr) && space.QuadPart < size * 5 / 2) return Finish(kFailed, "Not enough free disk space for the emotes.");

    const std::wstring zip = Root() + L"\\download.tmp";
    Http http;
    FILE* f = nullptr;
    if (!http.Get(Wide(url)) || _wfopen_s(&f, zip.c_str(), L"wb") || !f) return Finish(kFailed, "The emote download could not be started.");
    Sha256 hash;
    std::vector<char> buf(1 << 18);
    unsigned long long total = 0;
    bool ok = true;
    for (DWORD got = 0; ok && !g_cancel;) {
        if (!WinHttpReadData(http.request, buf.data(), static_cast<DWORD>(buf.size()), &got)) ok = false;
        if (!ok || !got) break;
        ok = fwrite(buf.data(), 1, got, f) == got;
        hash.Add(buf.data(), got);
        total += got;
        g_percent = static_cast<int>(total * 100 / size);
    }
    fclose(f);
    if (ok && total == size && (digest.empty() || hash.Hex() == digest)) {
        ok = Unpack(zip);
        DeleteFileW(zip.c_str());
        return Finish(ok ? kDone : kFailed, ok ? "Emotes installed." : "The downloaded emotes could not be unpacked.");
    }
    DeleteFileW(zip.c_str());
    Finish(kFailed, g_cancel ? "Emote download stopped." : "The emote download was incomplete or damaged. Try again.");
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
inline void StartDownload()
{
    if (Begin()) std::thread(detail::Download).detach();
}

// Unpacks a zip the player put in the folder. Returns false when there is none (or it was already imported).
inline bool StartImport(bool again)
{
    const std::wstring stampFile = Root() + L"\\imported.txt";
    WIN32_FIND_DATAW fd, best = {};
    HANDLE h = FindFirstFileW((Root() + L"\\*.zip").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    do if (fd.nFileSizeLow > best.nFileSizeLow || fd.nFileSizeHigh > best.nFileSizeHigh) best = fd;
    while (FindNextFileW(h, &fd));
    FindClose(h);
    char stamp[96];
    sprintf_s(stamp, "%lu %lu %lu %lu", best.nFileSizeHigh, best.nFileSizeLow, best.ftLastWriteTime.dwHighDateTime, best.ftLastWriteTime.dwLowDateTime);
    std::vector<char> old;
    if (!again && ReadFileTo(stampFile, old) && std::string(old.begin(), old.end()) == stamp) return false;
    if (!Begin()) return false;
    std::thread([zip = Root() + L"\\" + best.cFileName, stampFile, text = std::string(stamp)] {
        const bool ok = detail::Unpack(zip);
        FILE* f = nullptr;
        if (ok && !_wfopen_s(&f, stampFile.c_str(), L"wb") && f) { fwrite(text.data(), 1, text.size(), f); fclose(f); }
        detail::Finish(ok ? kDone : kFailed, ok ? "Emotes imported." : "That zip is not a full VI Emotes release.");
    }).detach();
    return true;
}

} // namespace media
