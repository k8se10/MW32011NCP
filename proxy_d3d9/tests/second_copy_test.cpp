// The guest's copy of the main save (second_copy_files.h), on folders of its own: the main save must come out untouched, and
// nothing may be deleted that NCP did not make.
#include "../src/second_copy_files.h"
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>

namespace fs = std::filesystem;
static int g_failed = 0;
#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); ++g_failed; } } while (0)
static void Put(const fs::path& p, const std::string& s) { std::ofstream(p, std::ios::binary) << s; }
static std::map<std::string, std::string> All(const fs::path& dir)
{
    std::map<std::string, std::string> m;
    for (const auto& e : fs::recursive_directory_iterator(dir)) {
        if (!e.is_regular_file()) continue;
        std::ifstream f(e.path(), std::ios::binary);
        m[fs::relative(e.path(), dir).string()] = std::string(std::istreambuf_iterator<char>(f), {});
    }
    return m;
}

int main()
{
    const fs::path game = fs::temp_directory_path() / ("ncp_second_copy_test_" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(game / "players2" / "save" / "autosave");
    Put(game / "players2" / "config.cfg", "bind A\n");
    Put(game / "players2" / "one.stat", std::string(8212, '\7'));
    Put(game / "players2" / "save" / "autosave" / "level.svg", "a level");
    const auto before = All(game / "players2");
    const fs::path guest = game / "ncpguest";
    const char* why = nullptr;
    {
        SecondCopy::GuestSave a, b;
        CHECK(a.Begin(game, &why));
        auto copy = All(guest);
        CHECK(copy.size() == before.size() + 1); // and the mark
        for (const auto& f : before) CHECK(copy[f.first] == f.second);
        CHECK(!b.Begin(game, &why) && why && strstr(why, "already running")); // the first one is still playing
        CHECK(All(guest).size() == before.size() + 1);
        Put(guest / "one.stat", "the guest's own progress");
        Put(guest / "new.svg", "x");
        fs::remove(guest / "config.cfg");
        a.End();
        CHECK(!fs::exists(guest));
        a.End(); // a second time does nothing
        CHECK(All(game / "players2") == before);
    }
    { // a crash left it there: the mark is a file nobody holds
        fs::create_directory(guest);
        Put(guest / "made_by_ncp.txt", "");
        Put(guest / "old.svg", "of last time");
        SecondCopy::GuestSave a;
        CHECK(a.Begin(game, &why));
        CHECK(!fs::exists(guest / "old.svg") && fs::exists(guest / "one.stat"));
        a.End();
        CHECK(!fs::exists(guest));
    }
    { // somebody else's folder of that name stays as it is
        fs::create_directory(guest);
        Put(guest / "mine.txt", "keep");
        SecondCopy::GuestSave a;
        CHECK(!a.Begin(game, &why));
        a.End();
        CHECK(All(guest).size() == 1 && All(guest)["mine.txt"] == "keep");
        fs::remove_all(guest);
    }
    { // the window's settings from the command line
        const auto s = SecondCopy::WindowSettings("\"D:\\a b\\iw5sp.exe\"  -ncp2 +set r_mode 1280x720 +set vid_xpos 40 +set name x +set r_displayMode \"windowed (no border)\" +set r_x");
        CHECK(s.size() == 3 && s[0].second == "1280x720" && s[1].first == "vid_xpos" && s[2].second == "windowed (no border)");
        const fs::path c = game / "c.cfg";
        Put(c, "seta r_mode \"2560x1440\"\r\nseta r_modeX \"1\"\r\nbind A \"+x\"\r\nseta r_displayMode \"fullscreen\"");
        CHECK(SecondCopy::WriteSettings(c, s));
        std::ifstream f(c, std::ios::binary);
        const std::string now(std::istreambuf_iterator<char>(f), {});
        CHECK(now == "seta r_mode \"1280x720\"\r\nseta r_modeX \"1\"\r\nbind A \"+x\"\r\nseta r_displayMode \"windowed (no border)\"\r\nseta vid_xpos \"40\"\r\n");
    }
    { // somebody who never played
        const fs::path fresh = game / "fresh";
        fs::create_directory(fresh);
        SecondCopy::GuestSave a;
        CHECK(a.Begin(fresh, &why) && fs::exists(fresh / "ncpguest"));
        a.End();
        CHECK(!fs::exists(fresh / "ncpguest"));
    }
    CHECK(All(game / "players2") == before);
    fs::remove_all(game);
    if (g_failed) { printf("second copy tests: %d failed\n", g_failed); return 1; }
    printf("second copy tests: all passed\n");
    return 0;
}
