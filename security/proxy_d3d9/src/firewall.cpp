// firewall.cpp -- the first stage of NSP's in-process firewall (design: re_notes/firewall_design.md): rate limits on
// the connectionless requests a hosting player answers for anyone. getinfo is the amplification case (a tiny request,
// a large reply); getchallenge and mrules are answered the same way. Each handler takes the sender's address, so the
// filter needs no packet parsing, and not calling a handler leaves the dispatcher's own cleanup intact.
//
// [Firewall] Mode in mw3ncp_config.ini: 0 = off, 1 = log only (default), 2 = enforce. Drop only, never rewrite.
// A handler whose signature does not resolve is left unhooked. iw5mp.exe only.

#include "netcode_fixes.h"
#include "firewall_logic.h"
#include "signature_scan.h"

#include <windows.h>
#include <cstdio>
#include <cstring>

namespace {

enum Rule { kGetInfo = 0, kGetChallenge, kServerRules, kRuleCount };

// Each signature matched exactly once in iw5mp.exe (offline count, 2026-12-12).
constexpr char kGetInfoSignature[] =
    "4C 8B DC 49 89 5B 10 49 89 73 18 49 89 7B 20 55 41 54 41 57 49 8D AB 78 F8 FF FF 48 81 EC 70 08 00 00";
constexpr char kGetChallengeSignature[] =
    "48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 48 89 4C 24 08 57 41 54 41 55 41 56 41 57 48 83 EC 60 48 63 05";
constexpr char kServerRulesSignature[] =
    "48 89 5C 24 08 48 89 6C 24 10 56 57 41 56 48 81 EC 80 00 00 00 48 8B DA 48 8B F1 BA 00 00 02 00";

// Far above what a server browser or a joining player sends: 10 at once then 4 a second from one address,
// 100 at once then 40 a second from everyone together.
constexpr netfw::Limits kLimits = { 10, 4, 100, 40 };

const char* const kRuleNames[kRuleCount] = { "getinfo", "getchallenge", "mrules" };

netfw::RateLimiter g_limiters[kRuleCount];
unsigned long long g_overLimit[kRuleCount] = {};
SRWLOCK g_lock = SRWLOCK_INIT;
int g_mode = 1;
FixHostServices g_fwHost{};

// True if the request should reach the game.
bool Allow(Rule rule, const void* adr)
{
    if (!adr || netfw::IsExempt(adr)) return true;

    AcquireSRWLockExclusive(&g_lock);
    const bool within = g_limiters[rule].Allow(netfw::SourceKey(adr), GetTickCount64(), kLimits);
    const unsigned long long count = within ? 0 : ++g_overLimit[rule];
    ReleaseSRWLockExclusive(&g_lock);

    if (within) return true;
    ReportSecurityEvent(g_fwHost, kNspEvFirewallOverLimit, static_cast<int>(rule), g_mode == 2 ? 1 : 0, g_mode == 2 ? 1 : 0);
    // The first few, then every thousandth, so a flood cannot fill the log.
    if (count <= 5 || count % 1000 == 0) {
        char buf[200];
        sprintf_s(buf, "[nsp-firewall] %s over the rate limit (%llu so far) -- %s", kRuleNames[rule], count,
                  g_mode == 2 ? "dropped" : "log only, passed on");
        g_fwHost.Log(buf);
    }
    return g_mode != 2;
}

using AddressHandler_t = void(__fastcall*)(void* adr);
using ServerRulesHandler_t = void(__fastcall*)(void* adr, void* msg);
AddressHandler_t g_realGetInfo = nullptr;
AddressHandler_t g_realGetChallenge = nullptr;
ServerRulesHandler_t g_realServerRules = nullptr;

void __fastcall Hook_GetInfo(void* adr)
{
    if (Allow(kGetInfo, adr)) g_realGetInfo(adr);
}

void __fastcall Hook_GetChallenge(void* adr)
{
    if (Allow(kGetChallenge, adr)) g_realGetChallenge(adr);
}

void __fastcall Hook_ServerRules(void* adr, void* msg)
{
    if (Allow(kServerRules, adr)) g_realServerRules(adr, msg);
}

// Same file the mod and loader use, beside the game executable. Missing file or key means log only.
int ReadMode()
{
    char path[MAX_PATH] = {};
    const DWORD n = GetModuleFileNameA(nullptr, path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return 1;
    char* slash = strrchr(path, '\\');
    if (!slash) return 1;
    slash[1] = '\0';
    if (strcat_s(path, "mw3ncp_config.ini") != 0) return 1;
    const int mode = static_cast<int>(GetPrivateProfileIntA("Firewall", "Mode", 1, path));
    return mode < 0 || mode > 2 ? 1 : mode;
}

bool Install(const char* signature, uintptr_t base, size_t size, void* detour, void** original)
{
    const SigScan::Result r = SigScan::FindPattern(signature, base, size);
    return r.found && g_fwHost.InstallHook(reinterpret_cast<void*>(r.address), detour, original);
}

} // namespace

void InstallNetFirewall(const FixHostServices& host)
{
    g_fwHost = host;
    g_mode = ReadMode();
    if (g_mode == 0) {
        host.Log("[nsp-firewall] off ([Firewall] Mode=0)");
        return;
    }
    void* moduleBase = host.GetGameModuleBase();
    if (!moduleBase) return;
    const auto base = reinterpret_cast<uintptr_t>(moduleBase);
    const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(moduleBase);
    const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    const size_t size = nt->OptionalHeader.SizeOfImage;

    const bool info = Install(kGetInfoSignature, base, size, reinterpret_cast<void*>(&Hook_GetInfo),
                              reinterpret_cast<void**>(&g_realGetInfo));
    const bool challenge = Install(kGetChallengeSignature, base, size, reinterpret_cast<void*>(&Hook_GetChallenge),
                                   reinterpret_cast<void**>(&g_realGetChallenge));
    const bool rules = Install(kServerRulesSignature, base, size, reinterpret_cast<void*>(&Hook_ServerRules),
                               reinterpret_cast<void**>(&g_realServerRules));
    char buf[220];
    sprintf_s(buf, "[nsp-firewall] %s mode; getinfo=%d getchallenge=%d mrules=%d (all 0 is expected on iw5sp.exe)",
              g_mode == 2 ? "enforce" : "log-only", info ? 1 : 0, challenge ? 1 : 0, rules ? 1 : 0);
    host.Log(buf);
}
