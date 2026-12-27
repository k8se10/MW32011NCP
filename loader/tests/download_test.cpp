// The updater's real download over the internet, with the connection broken on purpose again and again. Fetches one of this
// project's own release zips from GitHub: loader\tests\run_download_test.bat <url> <size> <sha256>.
#define NCP_UPDATER_CURRENT_VERSION "0.0.7-x64"
#define NCP_UPDATER_TEST_DROP_EVERY (7ull * 1024 * 1024)
#include "../src/update_checker.cpp"
#include <cstdarg>
namespace ncp_loader {
static std::string g_dir;
CoreExports g_core = {};
const char* GameDir() { return g_dir.c_str(); }
void* FindGameWindow() { return nullptr; }
void Log(const char* fmt, ...) { va_list a; va_start(a, fmt); printf("      "); vprintf(fmt, a); printf("\n"); va_end(a); }
bool VerifyFirstPartySignature(const char*, HANDLE*) { return false; }
}
using namespace ncp_loader;
int main(int argc, char** argv)
{
    if (argc < 5) return 2;
    g_dir = std::string(argv[1]) + "\\";
    const uint64_t size = _strtoui64(argv[3], nullptr, 10);
    int failed = 0;
    const auto check = [&](bool ok, const char* what) { printf("%s  %s\n", ok ? "ok  " : "FAIL", what); if (!ok) ++failed; };
    const DWORD t0 = GetTickCount();
    check(Download(argv[2], size, argv[4], Path("got.bin"), "test"), "whole and correct in spite of a broken connection every 7 MB");
    printf("      %lu s\n", (GetTickCount() - t0) / 1000);
    std::string bad = argv[4]; bad[0] = bad[0] == '0' ? '1' : '0';
    check(!Download(argv[2], size, bad, Path("got2.bin"), "test"), "a wrong checksum is refused");
    check(!Download(argv[2], size - 5, argv[4], Path("got3.bin"), "test"), "a wrong size is refused");
    printf(failed ? "%d FAILED\n" : "download: all passed\n", failed);
    return failed ? 1 : 0;
}
