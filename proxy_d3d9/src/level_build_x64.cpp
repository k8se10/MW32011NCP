#include "level_build_x64.h"
#include "overlay_hud.h"
#include "second_copy.h"
#include "../../loader/src/restart_game.h"
#if defined(_M_X64) || defined(_WIN64)

#include <windows.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

void LogFromController(const char* msg); // dllmain.cpp
extern "C" bool TryGetClcStateX64(int* outValue); // 0: the main menu, no level

namespace {

std::mutex g_lock; // everything below
LevelBuild::State g_state = LevelBuild::kIdle;
int g_percent = 0;
std::string g_text;
HANDLE g_job = nullptr;
std::string g_name; // whose level it is, when NCP builds it by itself
bool g_cancel = false;

struct Order { std::wstring folder; std::vector<std::wstring> levels; unsigned needMb; };

void Say(const char* format, ...)
{
    char b[600];
    va_list a;
    va_start(a, format);
    _vsnprintf_s(b, _TRUNCATE, format, a);
    va_end(a);
    LogFromController((std::string("[level-build] ") + b).c_str());
}

void Set(LevelBuild::State state, int percent, const std::string& text)
{
    std::lock_guard<std::mutex> l(g_lock);
    g_state = state;
    g_percent = percent;
    g_text = text;
}

std::string Utf8(const std::wstring& w)
{
    if (w.empty()) return "";
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}
std::string Json(const std::wstring& w)
{
    std::string o = "\"";
    for (const char c : Utf8(w)) { if (c == '\\' || c == '"') o += '\\'; o += c; }
    return o + "\"";
}
std::wstring GameDir()
{
    wchar_t p[2048];
    const DWORD n = GetModuleFileNameW(nullptr, p, 2048);
    std::wstring s(p, n < 2048 ? n : 0);
    return s.substr(0, s.find_last_of(L'\\') + 1);
}
bool Exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

// A folder of ours with all that is in it. A link in it is taken away, what it points at is not touched.
void DeleteTree(const std::wstring& dir)
{
    WIN32_FIND_DATAW f;
    const HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &f);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            const std::wstring name = f.cFileName, path = dir + L"\\" + name;
            if (name == L"." || name == L"..") continue;
            const bool folder = (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0, link = (f.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
            if (folder && !link) DeleteTree(path);
            else if (folder) RemoveDirectoryW(path.c_str());
            else DeleteFileW(path.c_str());
        } while (FindNextFileW(h, &f));
        FindClose(h);
    }
    RemoveDirectoryW(dir.c_str());
}

// zone\<language>: the one the game says it is in (localization.txt), else the one that is there.
std::wstring ZoneDir(const std::wstring& game)
{
    char line[64] = {};
    FILE* f = nullptr;
    if (_wfopen_s(&f, (game + L"localization.txt").c_str(), L"r") == 0 && f) { fgets(line, sizeof(line), f); fclose(f); }
    std::wstring language;
    for (const char* c = line; *c && isalpha(static_cast<unsigned char>(*c)); ++c) language += static_cast<wchar_t>(*c);
    if (!language.empty() && Exists(game + L"zone\\" + language + L"\\common.ff")) return game + L"zone\\" + language;
    WIN32_FIND_DATAW d;
    std::wstring found;
    const HANDLE h = FindFirstFileW((game + L"zone\\*").c_str(), &d);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            const std::wstring dir = game + L"zone\\" + d.cFileName;
            if (d.cFileName[0] != L'.' && Exists(dir + L"\\common.ff")) found = dir;
        } while (found.empty() && FindNextFileW(h, &d));
        FindClose(h);
    }
    return found;
}

bool Cancelled() { std::lock_guard<std::mutex> l(g_lock); return g_cancel; }

std::string Build(const Order& o) // what went wrong, or nothing
{
    const std::wstring game = GameDir(), tools = game + L"tools\\level_builder", recipe = game + L"plugins\\" + o.folder, work = game + L"ncp_level_work", python = tools + L"\\python\\python.exe";
    if (!Exists(python) || !Exists(tools + L"\\Linker.exe") || !Exists(tools + L"\\Unlinker.exe")) return "A part of MW32011NCP is missing: the folder tools\\level_builder. Copy everything in the release zip into the game's folder.";
    const std::wstring zones = ZoneDir(game);
    if (zones.empty()) return "The game's own files were not found (zone).";
    for (const std::wstring& l : o.levels) if (Exists(zones + L"\\" + l + L".ff")) return "The game has a file of that name itself.";
    DeleteTree(work); // (what a build that was interrupted left)
    ULARGE_INTEGER space = {};
    if (o.needMb && GetDiskFreeSpaceExW(game.c_str(), &space, nullptr, nullptr) && space.QuadPart / (1024 * 1024) < o.needMb)
        return "There is not enough free disk space: it needs " + std::to_string(o.needMb) + " MB for a few minutes, " + std::to_string(space.QuadPart / (1024 * 1024)) + " MB are free.";
    CreateDirectoryW(work.c_str(), nullptr);
    CreateDirectoryW((work + L"\\out").c_str(), nullptr);

    FILE* f = nullptr;
    if (_wfopen_s(&f, (work + L"\\job.json").c_str(), L"wb") != 0 || !f) return "The game's folder cannot be written to.";
    std::string levels;
    for (const std::wstring& l : o.levels) levels += (levels.empty() ? "" : ", ") + Json(l);
    const std::string job = "{\n \"version\": 1,\n \"game\": " + Json(game.substr(0, game.size() - 1)) + ",\n \"zones\": " + Json(zones) + ",\n \"tools\": " + Json(tools) +
        ",\n \"recipe\": " + Json(recipe) + ",\n \"work\": " + Json(work) + ",\n \"out\": " + Json(work + L"\\out") + ",\n \"levels\": [" + levels + "]\n}\n";
    fwrite(job.data(), 1, job.size(), f);
    fclose(f);

    // The recipe runs as a program of its own, below everything else, and never longer than the game.
    SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, TRUE };
    HANDLE read = nullptr, write = nullptr, none = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    if (!CreatePipe(&read, &write, &sa, 0)) { CloseHandle(none); return "Windows did not allow it (1)."; }
    SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
    const HANDLE job_ = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit = {};
    limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_PRIORITY_CLASS;
    limit.BasicLimitInformation.PriorityClass = BELOW_NORMAL_PRIORITY_CLASS;
    SetInformationJobObject(job_, JobObjectExtendedLimitInformation, &limit, sizeof(limit));
    std::wstring line = L"\"" + python + L"\" -u \"" + recipe + L"\\recipe.py\" \"" + work + L"\\job.json\"";
    STARTUPINFOW si{ sizeof(si) };
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = none;
    si.hStdOutput = si.hStdError = write;
    PROCESS_INFORMATION pi = {};
    const BOOL started = CreateProcessW(python.c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED | BELOW_NORMAL_PRIORITY_CLASS, nullptr, tools.c_str(), &si, &pi);
    const DWORD why = GetLastError();
    CloseHandle(write);
    CloseHandle(none);
    if (!started) { CloseHandle(read); CloseHandle(job_); return "The level tools could not be started (" + std::to_string(why) + ")."; }
    AssignProcessToJobObject(job_, pi.hProcess);
    { std::lock_guard<std::mutex> l(g_lock); g_job = job_; }
    ResumeThread(pi.hThread);

    FILE* log = nullptr;
    _wfopen_s(&log, (game + L"ncp_level_build.log").c_str(), L"wb");
    std::string have, last;
    char b[4096];
    for (DWORD n = 0; ReadFile(read, b, sizeof(b), &n, nullptr) && n;) {
        if (log) { fwrite(b, 1, n, log); fflush(log); }
        have.append(b, n);
        for (size_t e; (e = have.find('\n')) != std::string::npos; have.erase(0, e + 1)) {
            std::string s = have.substr(0, e);
            while (!s.empty() && s.back() == '\r') s.pop_back();
            int percent = 0, at = 0;
            if (sscanf_s(s.c_str(), "NCP %d %n", &percent, &at) == 1 && at) Set(LevelBuild::kRunning, percent < 0 ? 0 : percent > 100 ? 100 : percent, s.substr(static_cast<size_t>(at)));
            else if (!s.empty()) last = s;
        }
        if (have.size() > 65536) have.clear();
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    if (log) fclose(log);
    { std::lock_guard<std::mutex> l(g_lock); g_job = nullptr; }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(read);
    CloseHandle(job_);

    std::string wrong;
    if (Cancelled()) wrong = "Stopped.";
    else if (code) { Say("the recipe ended with %lu: %s", code, last.c_str()); wrong = "The level could not be built. ncp_level_build.log says why."; }
    CreateDirectoryW((game + L"plugins\\levels").c_str(), nullptr);
    for (const std::wstring& l : o.levels) {
        if (!wrong.empty()) break;
        const std::wstring from = work + L"\\out\\" + l + L".ff";
        if (!Exists(from)) wrong = "The level could not be built: a file is missing.";
        else if (!MoveFileExW(from.c_str(), (game + L"plugins\\levels\\" + l + L".ff").c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED)) wrong = "The level is built but could not be put in place (" + std::to_string(GetLastError()) + ").";
    }
    DeleteTree(work);
    return wrong;
}

DWORD WINAPI Run(LPVOID p)
{
    Order* o = static_cast<Order*>(p);
    const ULONGLONG t = GetTickCount64();
    // Two copies of the game share one folder: one builds at a time.
    const HANDLE one = CreateMutexW(nullptr, FALSE, L"Local\\MW32011NCP_LevelBuild");
    while (one && WaitForSingleObject(one, 500) == WAIT_TIMEOUT && !Cancelled()) {}
    std::string wrong = "Stopped.";
    if (!Cancelled()) { Set(LevelBuild::kRunning, 0, "Getting ready"); wrong = Build(*o); }
    if (one) { ReleaseMutex(one); CloseHandle(one); }
    Set(wrong.empty() ? LevelBuild::kDone : LevelBuild::kFailed, wrong.empty() ? 100 : 0, wrong);
    Say("%s after %llu s%s%s", wrong.empty() ? "done" : "failed", (GetTickCount64() - t) / 1000, wrong.empty() ? "" : ": ", wrong.c_str());
    delete o;
    return 0;
}

// ---- by itself, for installed add-ons ----
std::wstring Value(const std::wstring& file, const wchar_t* section, const wchar_t* key)
{
    wchar_t b[600];
    GetPrivateProfileStringW(section, key, L"", b, 600, file.c_str());
    return b;
}
struct Wanted { std::wstring folder, levels, stamp, text; std::string name; unsigned needMb; };
bool Next(const std::wstring& game, const std::vector<std::wstring>& failed, Wanted& out) // the first add-on whose levels are not there
{
    std::vector<std::wstring> records;
    WIN32_FIND_DATAW f;
    const HANDLE h = FindFirstFileW((game + L"plugins\\*.addon").c_str(), &f);
    if (h == INVALID_HANDLE_VALUE) return false;
    do records.push_back(f.cFileName); while (FindNextFileW(h, &f));
    FindClose(h);
    for (const std::wstring& r : records) {
        const std::wstring record = game + L"plugins\\" + r, stamp = r.substr(0, r.size() - 6) + L" r" + Value(record, L"Addon", L"revision");
        for (int i = 0; i < 100000; ++i) {
            const std::wstring file = Value(record, L"Files", std::to_wstring(i).c_str());
            if (file.empty()) break;
            static const std::wstring kEnd = L"\\level.recipe", kIn = L"plugins\\";
            if (file.size() <= kEnd.size() + kIn.size() || _wcsicmp(file.c_str() + file.size() - kEnd.size(), kEnd.c_str()) != 0 || _wcsnicmp(file.c_str(), kIn.c_str(), kIn.size()) != 0 || !Exists(game + file)) continue;
            bool mine = false;
            for (const std::wstring& x : failed) mine = mine || x == file;
            if (mine) continue; // once a start
            const std::wstring levels = Value(game + file, L"Level", L"levels"), first = levels.substr(0, levels.find(L';'));
            bool there = !first.empty() && Value(game + L"plugins\\levels\\" + first + L".built", L"Level", L"from") == stamp;
            for (size_t at = 0; there && at < levels.size();) {
                const size_t e = levels.find(L';', at) == std::wstring::npos ? levels.size() : levels.find(L';', at);
                if (e > at) there = Exists(game + L"plugins\\levels\\" + levels.substr(at, e - at) + L".ff");
                at = e + 1;
            }
            if (there || first.empty()) continue;
            out = { file.substr(kIn.size(), file.size() - kIn.size() - kEnd.size()), levels, game + L"plugins\\levels\\" + first + L".built", stamp, Utf8(Value(game + file, L"Level", L"name")), static_cast<unsigned>(_wtoi(Value(game + file, L"Level", L"needMb").c_str())) };
            if (out.name.empty()) out.name = Utf8(r.substr(0, r.size() - 6));
            return true;
        }
    }
    return false;
}

// The player waits in the main menu while an event or another level is got ready: an add-on just installed cannot work
// before, and a level half built is none.
constexpr int kLevelModal = 0x4E43504C, kUpdateModal = 0x4E435055, kAddonModal = 0x4E435041; // the last two: update_checker.cpp
std::string Bar(int percent) { std::string b = "["; for (int i = 0; i < 25; ++i) b += i * 4 < percent ? '#' : '-'; return b + "]"; }
void Show(const std::string& text, unsigned flags)
{
    if (!UpdateTaggedModal(kLevelModal, text.c_str(), flags)) ShowTaggedModal(kLevelModal, text.c_str(), flags);
}

DWORD WINAPI Auto(LPVOID)
{
    const std::wstring game = GameDir();
    std::vector<std::wstring> failed;
    for (Sleep(12000);; Sleep(2000)) {
        int state = -1;
        if (!TryGetClcStateX64(&state) || state != 0) continue; // in the main menu only
        if (IsTaggedModalShownOrQueued(kUpdateModal) || IsTaggedModalShownOrQueued(kAddonModal)) continue; // the updater is not through
        Wanted w;
        if (!Next(game, failed, w)) continue;
        const std::string folder = Utf8(w.folder), levels = Utf8(w.levels);
        const std::wstring tried = L"plugins\\" + w.folder + L"\\level.recipe";
        { std::lock_guard<std::mutex> l(g_lock); g_name = w.name; }
        DeleteFileW(w.stamp.c_str());
        if (!LevelBuild::Start(folder.c_str(), levels.c_str(), w.needMb)) { // a plugin is having one built, or the recipe names what it may not
            { std::lock_guard<std::mutex> l(g_lock); g_name.clear(); if (g_state == LevelBuild::kWaiting || g_state == LevelBuild::kRunning) continue; }
            Say("%s: the recipe is not usable", w.name.c_str());
            failed.push_back(tried);
            continue;
        }
        char text[300];
        int percent = 0;
        bool putOff = false;
        // Whoever installed it wanted it, so it runs to its end and one stray Esc does not throw it away (since v0.0.8). Only
        // when nothing has moved for ten minutes can it be stopped: nobody is ever locked out of the game by it.
        int lastPercent = -1;
        ULONGLONG movedMs = GetTickCount64();
        LevelBuild::State s;
        while ((s = LevelBuild::Get(&percent, text, sizeof(text))) == LevelBuild::kWaiting || s == LevelBuild::kRunning) {
            if (percent != lastPercent) { lastPercent = percent; movedMs = GetTickCount64(); }
            const bool stuck = GetTickCount64() - movedMs > 10 * 60 * 1000;
            Show(w.name + "\n\nGetting it ready from your own game files. This happens once and takes a few minutes.\n\n" + text + ": " + std::to_string(percent) + "%\n" + Bar(percent) + (stuck ? "\n\nNothing has moved for a while. Esc / B: stop it, it starts again with the game" : "\n\nThe game goes on by itself when it is done."),
                kModalFlagBusy | kModalFlagHold | (stuck ? kModalFlagCancelable : 0));
            Sleep(250);
            if (TakeTaggedModalChoice(kLevelModal) == ModalChoice::Cancel && stuck) { putOff = true; LevelBuild::Cancel(); }
        }
        { std::lock_guard<std::mutex> l(g_lock); g_name.clear(); }
        if (s == LevelBuild::kDone) {
            WritePrivateProfileStringW(L"Level", L"from", w.text.c_str(), w.stamp.c_str());
            Wanted more;
            if (Next(game, failed, more)) continue; // another one: restart once, after the last
            std::wstring dll = w.text.substr(0, w.text.find(L' ')) + L".dll";
            if (GetModuleHandleW(dll.c_str())) { Show(w.name + " is ready.\n\nA / Enter to continue:", 0); continue; } // it runs already: only its level was missing
            Show(w.name + " is ready.\n\nThe game closes and opens again now...", kModalFlagBusy | kModalFlagHold);
            Sleep(4000);
            WritePrivateProfileStringW(L"Addons", L"UnfinishedStarts", L"0", (game + L"mw3ncp_state.ini").c_str()); // (this start did not fail: the loader counts those)
            restart_game::Now(&LogFromController);
            Show(w.name + " is ready.\n\nRestart the game to use it.\n\nA / Enter to continue:", 0);
            continue;
        }
        failed.push_back(tried);
        if (putOff) CloseTaggedModal(kLevelModal);
        else Show(w.name + " could not be got ready.\n\n" + text + "\n\nIt is tried again at the next start.\n\nA / Enter to continue:", 0);
    }
}

} // namespace

namespace LevelBuild {

void StartAuto()
{
    if (SecondCopy::Number() > 1) return; // the first copy of the game does it for all
    if (const HANDLE t = CreateThread(nullptr, 0, &Auto, nullptr, 0, nullptr)) CloseHandle(t);
}

bool Progress(char* text, unsigned textSize, int* percent)
{
    std::lock_guard<std::mutex> l(g_lock);
    if (g_state != kWaiting && g_state != kRunning) return false;
    *percent = g_percent;
    strncpy_s(text, textSize, ((g_name.empty() ? std::string() : g_name + ": ") + g_text).c_str(), _TRUNCATE);
    return true;
}

bool Start(const char* folder, const char* levels, unsigned needMb)
{
    if (!folder || !levels || !*folder || strstr(folder, "..") || strpbrk(folder, ":/*?\"<>|") || folder[0] == '\\') return false;
    Order* o = new Order{ std::wstring(folder, folder + strlen(folder)), {}, needMb };
    std::wstring name;
    for (const char* c = levels;; ++c) {
        if (*c && *c != ';') { // only names of our own kind: a level of the game is never replaced
            if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '_')) { delete o; return false; }
            name += static_cast<wchar_t>(*c);
            continue;
        }
        if (!name.empty()) {
            if (name.compare(0, 3, L"ncp") != 0 && name.compare(0, 6, L"so_ncp") != 0) { delete o; return false; }
            o->levels.push_back(name);
            name.clear();
        }
        if (!*c) break;
    }
    if (o->levels.empty()) { delete o; return false; }
    {
        std::lock_guard<std::mutex> l(g_lock);
        if (g_state == kWaiting || g_state == kRunning) { delete o; return false; }
        g_state = kWaiting;
        g_percent = 0;
        g_text = "Waiting";
        g_cancel = false;
    }
    const HANDLE t = CreateThread(nullptr, 0, &Run, o, 0, nullptr);
    if (!t) { delete o; Set(kFailed, 0, "Windows did not allow it (2)."); return false; }
    CloseHandle(t);
    Say("started: %s from plugins\\%s", levels, folder);
    return true;
}

State Get(int* percent, char* text, unsigned textSize)
{
    std::lock_guard<std::mutex> l(g_lock);
    if (percent) *percent = g_percent;
    if (text && textSize) strncpy_s(text, textSize, g_text.c_str(), _TRUNCATE);
    return g_state;
}

void Cancel()
{
    std::lock_guard<std::mutex> l(g_lock);
    if (g_state != kWaiting && g_state != kRunning) return;
    g_cancel = true;
    if (g_job) TerminateJobObject(g_job, 1);
}

} // namespace LevelBuild

#endif
