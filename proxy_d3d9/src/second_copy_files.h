// The guest's save: a copy of the main one for as long as the second copy of the game runs. Its own file, so
// tests/second_copy_test.cpp can try it on folders of its own.
#pragma once
#include <windows.h>
#include <filesystem>
#include <string>

namespace SecondCopy {

constexpr const char* kSaves = "players2";      // the game's own folder
constexpr const char* kGuestSaves = "ncpguest"; // as long as the other: it takes its place in the program
static_assert(sizeof("players2") == sizeof("ncpguest"));

class GuestSave
{
public:
    // Copies <game>\players2 to <game>\ncpguest. A file in there that stays open says it is ours and in use.
    bool Begin(const std::filesystem::path& game, const char** why)
    {
        namespace fs = std::filesystem;
        std::error_code e;
        const fs::path from = game / kSaves, to = game / kGuestSaves, mark = to / kMark;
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
        if (folder_.filename() == kGuestSaves) std::filesystem::remove_all(folder_, e);
    }
private:
    static bool No(const char** why, const char* text) { *why = text; return false; }
    static constexpr const wchar_t* kMark = L"made_by_ncp.txt";
    std::filesystem::path folder_;
    HANDLE mark_ = INVALID_HANDLE_VALUE;
};

} // namespace SecondCopy
