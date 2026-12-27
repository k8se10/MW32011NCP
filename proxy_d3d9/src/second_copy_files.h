// The guest's save: a copy of the main one for as long as the second copy of the game runs. Its own file, so
// tests/second_copy_test.cpp can try it on folders of its own.
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace SecondCopy {

constexpr const char* kSaves = "players2";      // the game's own folder
constexpr const char* kGuestSaves = "ncpguest"; // as long as the other: it takes its place in the program
static_assert(sizeof("players2") == sizeof("ncpguest"));
inline std::string GuestFolder(int copy) { return copy <= 2 ? kGuestSaves : std::string("ncpgst") + static_cast<char>('0' + copy / 10) + static_cast<char>('0' + copy % 10); } // as long, too

using Settings = std::vector<std::pair<std::string, std::string>>;

// "+set r_mode 1280x720" and the like in a command line: the picture's, the window's and the sound's settings (r_..., vid_..., snd_...) and the frame rate only.
inline Settings WindowSettings(const std::string& commandLine)
{
    std::vector<std::string> words;
    for (size_t at = 0; at < commandLine.size();) {
        if (commandLine[at] == ' ') { ++at; continue; }
        const bool quoted = commandLine[at] == '"';
        const size_t from = at + (quoted ? 1 : 0), to = (std::min)(commandLine.find(quoted ? '"' : ' ', from), commandLine.size());
        words.push_back(commandLine.substr(from, to - from));
        at = to + 1;
    }
    Settings out;
    for (size_t i = 0; i + 2 < words.size(); ++i)
        if (words[i] == "+set" && (words[i + 1].rfind("r_", 0) == 0 || words[i + 1].rfind("vid_", 0) == 0 || words[i + 1].rfind("snd_", 0) == 0 || words[i + 1] == "com_maxfps") &&
            words[i + 2].find_first_of("\"\r\n;") == std::string::npos) out.emplace_back(words[i + 1], words[i + 2]);
    return out;
}

// Writes them into a config.cfg. The game reads that file after its command line, so there they would lose to it.
inline bool WriteSettings(const std::filesystem::path& config, const Settings& settings)
{
    std::string text;
    {
        std::ifstream in(config, std::ios::binary);
        text.assign(std::istreambuf_iterator<char>(in), {});
    }
    for (const auto& s : settings) {
        const std::string head = "seta " + s.first + " ", line = head + '"' + s.second + '"';
        size_t at = text.rfind(head, 0) == 0 ? 0 : text.find("\n" + head);
        if (at == std::string::npos) {
            if (!text.empty() && text.back() != '\n') text += "\r\n";
            text += line + "\r\n";
            continue;
        }
        if (text[at] == '\n') ++at;
        text.replace(at, (std::min)(text.find_first_of("\r\n", at), text.size()) - at, line);
    }
    std::ofstream out(config, std::ios::binary | std::ios::trunc);
    out << text;
    return out.good();
}

class GuestSave
{
public:
    // Copies <game>\players2 to <game>\ncpguest. A file in there that stays open says it is ours and in use.
    bool Begin(const std::filesystem::path& game, const char** why, const std::string& name = kGuestSaves)
    {
        namespace fs = std::filesystem;
        std::error_code e;
        const fs::path from = game / kSaves, to = game / name, mark = to / kMark;
        if (fs::exists(to, e)) { // left over from a crash, or in use, or not ours
            if (!fs::exists(mark, e)) return No(why, "There is a folder called ncpguest in the game folder that NCP did not make.");
            if (!DeleteFileW(mark.c_str())) return No(why, "A second copy of the game is already running.");
            fs::remove_all(to, e);
            if (fs::exists(to, e)) return No(why, "The guest's save of last time (folder ncpguest) could not be deleted.");
        }
        if (!fs::create_directory(to, e)) return No(why, "The folder for the guest's save could not be made.");
        mark_ = CreateFileW(mark.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (mark_ == INVALID_HANDLE_VALUE) return No(why, "The folder for the guest's save cannot be written to.");
        folder_ = to;
        name_ = name;
        if (fs::exists(from, e)) {
            fs::copy(from, to, fs::copy_options::recursive | fs::copy_options::skip_symlinks, e);
            if (e) { End(); return No(why, "The main save could not be copied for the guest."); }
        }
        return true;
    }
    void End()
    {
        if (mark_ == INVALID_HANDLE_VALUE) return;
        CloseHandle(mark_);
        mark_ = INVALID_HANDLE_VALUE;
        std::error_code e;
        if (folder_.filename() == name_) std::filesystem::remove_all(folder_, e);
    }
private:
    static bool No(const char** why, const char* text) { *why = text; return false; }
    static constexpr const wchar_t* kMark = L"made_by_ncp.txt";
    std::filesystem::path folder_;
    std::string name_;
    HANDLE mark_ = INVALID_HANDLE_VALUE;
};

} // namespace SecondCopy
