// Plugin API host (2026-12-08; moved here from proxy_d3d9/src/plugin_loader.cpp when the loader split from the core).
// Same API v1 contract as before -- see mw3ncp_plugin_api.h and PLUGIN_API.md. The loader has its own MinHook
// instance for InstallHook/RemoveHook; the core mod keeps its own for its hooks (they never target the same function).

#include <windows.h>
#include <cstdio>
#include <cstring>

#include "loader_common.h"
#include <bcrypt.h>
#include "ncp_signing_pubkey.h"
#include "MinHook.h"

namespace ncp_loader {
namespace {

constexpr int kMaxPlugins = 32;
HMODULE g_plugins[kMaxPlugins] = {};
MW3NCP_PluginShutdownFn g_shutdownFns[kMaxPlugins] = {};
int g_pluginCount = 0;

// Modules receiving the Direct3DCreate9 events: the core plus every loaded plugin.
constexpr int kMaxEventModules = kMaxPlugins + 1;
MW3NCP_OnBeforeDirect3DCreate9Fn g_beforeFns[kMaxEventModules] = {};
MW3NCP_OnDirect3DCreate9Fn g_afterFns[kMaxEventModules] = {};
int g_eventModuleCount = 0;

// Greenlit plugins: load even with [Plugins] Enabled=0 (first-party, shipped in the release zip).
// Each also gets its OWN individual [Plugins] ini key (default 1, i.e. unchanged behavior for
// anyone who's never touched it) -- added 2026-12-12, direct instruction: "add config toggles for
// our internal secured plugins individually so people can use nsp without ncp on and vice versa."
// This is deliberately a per-plugin key, not one shared "greenlit plugins on/off" switch, since the
// whole point is independent control -- a future second greenlit plugin gets its own row here, not
// a shared flag with this one. See loader_main.cpp's matching [General] NcpCoreEnabled for the core
// mod's own half of this same ask.
struct GreenlitPlugin { const char* filename; const char* iniKey; };
constexpr GreenlitPlugin kGreenlitPlugins[] = {
    { "mw32011nsp_security.dll", "NetcodeSecurityEnabled" },
};
constexpr const char* kCorePluginFilename = "mw32011ncp.dll"; // loaded by loader_main.cpp, not as an API plugin

// Returns the greenlit entry for `filename`, or nullptr if it isn't one.
const GreenlitPlugin* FindGreenlit(const char* filename)
{
    for (const GreenlitPlugin& g : kGreenlitPlugins) {
        if (_stricmp(filename, g.filename) == 0) return &g;
    }
    return nullptr;
}

// Whitelisting is by NAME and by SIGNATURE: a greenlit plugin must carry <dll>.sig, a 64-byte ECDSA P-256 signature
// over the SHA-256 of the file, made with the project's first-party key (public half embedded in ncp_signing_pubkey.h,
// private half never in the repo). A wrong name, a swapped DLL or a missing/forged .sig means "third-party": it then
// loads only under [Plugins] Enabled=1 (UNSECURED MODE). The file stays write-locked from the check until it is loaded.
bool VerifyFirstPartySignature(const char* dllPath, HANDLE* outHold)
{
    *outHold = INVALID_HANDLE_VALUE;
    char sigPath[MAX_PATH + 8];
    sprintf_s(sigPath, "%s.sig", dllPath);
    HANDLE hs = CreateFileA(sigPath, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hs == INVALID_HANDLE_VALUE) return false;
    UCHAR sig[128] = {};
    DWORD sigLen = 0;
    const BOOL sigOk = ReadFile(hs, sig, sizeof(sig), &sigLen, nullptr);
    CloseHandle(hs);
    if (!sigOk || sigLen != 64) return false;

    HANDLE hf = CreateFileA(dllPath, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return false;
    BCRYPT_ALG_HANDLE hash = nullptr, ecdsa = nullptr;
    BCRYPT_HASH_HANDLE h = nullptr;
    BCRYPT_KEY_HANDLE key = nullptr;
    bool ok = false;
    UCHAR digest[32] = {};
    UCHAR buf[65536];
    if (BCryptOpenAlgorithmProvider(&hash, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 && BCryptCreateHash(hash, &h, nullptr, 0, nullptr, 0, 0) == 0) {
        DWORD got = 0;
        bool readOk = true;
        for (;;) {
            if (!ReadFile(hf, buf, sizeof(buf), &got, nullptr)) { readOk = false; break; }
            if (got == 0) break;
            if (BCryptHashData(h, buf, got, 0) != 0) { readOk = false; break; }
        }
        if (readOk && BCryptFinishHash(h, digest, sizeof(digest), 0) == 0 &&
            BCryptOpenAlgorithmProvider(&ecdsa, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) == 0 &&
            BCryptImportKeyPair(ecdsa, nullptr, BCRYPT_ECCPUBLIC_BLOB, &key, const_cast<PUCHAR>(kNcpFirstPartyPublicKey), sizeof(kNcpFirstPartyPublicKey), 0) == 0) {
            ok = BCryptVerifySignature(key, nullptr, digest, sizeof(digest), sig, 64, 0) == 0;
        }
    }
    if (key) BCryptDestroyKey(key);
    if (ecdsa) BCryptCloseAlgorithmProvider(ecdsa, 0);
    if (h) BCryptDestroyHash(h);
    if (hash) BCryptCloseAlgorithmProvider(hash, 0);
    if (!ok) { CloseHandle(hf); return false; }
    *outHold = hf; // keep the write lock until the plugin is loaded
    return true;
}

int Api_InstallHook(void* target, void* detour, void** outOriginal)
{
    if (!target || !detour) return 0;
    MH_STATUS s = MH_CreateHook(target, detour, outOriginal);
    if (s != MH_OK) {
        Log("[plugin-api] InstallHook(%p) failed: MH_CreateHook = %d", target, static_cast<int>(s));
        return 0;
    }
    s = MH_EnableHook(target);
    if (s != MH_OK) {
        Log("[plugin-api] InstallHook(%p) failed: MH_EnableHook = %d", target, static_cast<int>(s));
        MH_RemoveHook(target);
        return 0;
    }
    return 1;
}

int Api_RemoveHook(void* target)
{
    if (!target) return 0;
    MH_DisableHook(target);
    return MH_RemoveHook(target) == MH_OK ? 1 : 0;
}

int Api_ReadMemory(const void* addr, void* out, unsigned long size)
{
    if (!addr || !out || size == 0) return 0;
    __try {
        memcpy(out, addr, size);
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

int Api_WriteMemory(void* addr, const void* buffer, unsigned long size)
{
    if (!addr || !buffer || size == 0) return 0;
    __try {
        memcpy(addr, buffer, size);
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

void Api_Log(const char* msg)
{
    if (!msg) return;
    if (g_core.log) g_core.log(msg); // keeps plugin lines in proxy_d3d9.log beside the core's, as before the split
    else Log("%s", msg);
}

void* Api_GetGameWindow() { return FindGameWindow(); }
void* Api_GetGameModuleBase() { return reinterpret_cast<void*>(GetModuleHandleA(nullptr)); }

void Api_SetTextGlyphColorOverride(MW3NCP_ColorOverrideFn callback)
{
    if (g_core.setTextGlyphColorOverride) g_core.setTextGlyphColorOverride(callback); // the core draws all text
}

// ---- API version 2 (2026-12-11): executable memory, pattern scanning, module lookup, hook enable, core API -------

int Api_WriteMemoryProtected(void* addr, const void* buffer, unsigned long size)
{
    if (!addr || !buffer || size == 0) return 0;
    DWORD oldProtect = 0;
    if (!VirtualProtect(addr, size, PAGE_EXECUTE_READWRITE, &oldProtect)) return 0;
    int ok = 0;
    __try {
        memcpy(addr, buffer, size);
        ok = 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = 0;
    }
    DWORD ignored = 0;
    VirtualProtect(addr, size, oldProtect, &ignored);
    if (ok) FlushInstructionCache(GetCurrentProcess(), addr, size);
    return ok;
}

void* Api_GetModule(const char* moduleName)
{
    return reinterpret_cast<void*>(GetModuleHandleA(moduleName)); // NULL name = the main executable
}

int Api_EnableHook(void* target, int enable)
{
    if (!target) return 0;
    return (enable ? MH_EnableHook(target) : MH_DisableHook(target)) == MH_OK ? 1 : 0;
}

// Parses "48 8B ?? 10" into bytes plus a wildcard mask. Returns the length, or 0 on a malformed pattern.
size_t ParsePattern(const char* pattern, unsigned char* bytes, bool* wild, size_t maxLen)
{
    size_t len = 0;
    const char* p = pattern;
    while (*p) {
        while (*p == ' ') ++p;
        if (!*p) break;
        if (len >= maxLen) return 0;
        if (*p == '?') {
            wild[len] = true; bytes[len] = 0;
            while (*p == '?') ++p;
        } else {
            char* end = nullptr;
            const unsigned long v = strtoul(p, &end, 16);
            if (end == p || end - p > 2 || v > 0xFF) return 0;
            wild[len] = false; bytes[len] = static_cast<unsigned char>(v);
            p = end;
        }
        ++len;
        if (*p && *p != ' ') return 0;
    }
    return len;
}

void* Api_FindPattern(const char* moduleName, const char* pattern, int* outMatchCount)
{
    if (outMatchCount) *outMatchCount = 0;
    if (!pattern) return nullptr;
    unsigned char bytes[256];
    bool wild[256];
    const size_t len = ParsePattern(pattern, bytes, wild, sizeof(bytes));
    if (len == 0) return nullptr;
    const HMODULE mod = GetModuleHandleA(moduleName);
    if (!mod) return nullptr;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(mod);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const unsigned char*>(mod) + dos->e_lfanew);
    const unsigned char* base = reinterpret_cast<const unsigned char*>(mod);
    const size_t imageSize = nt->OptionalHeader.SizeOfImage;
    const unsigned char* firstHit = nullptr;
    int hits = 0;
    // Walk the image page range by VirtualQuery so unreadable pages are skipped instead of faulting.
    const unsigned char* cursor = base;
    const unsigned char* const end = base + imageSize;
    while (cursor < end) {
        MEMORY_BASIC_INFORMATION mbi = {};
        if (VirtualQuery(cursor, &mbi, sizeof(mbi)) == 0) break;
        const unsigned char* regionEnd = reinterpret_cast<const unsigned char*>(mbi.BaseAddress) + mbi.RegionSize;
        if (regionEnd > end) regionEnd = end;
        const bool readable = mbi.State == MEM_COMMIT && !(mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) &&
                              (mbi.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ |
                                              PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY));
        if (readable && static_cast<size_t>(regionEnd - cursor) >= len) {
            __try {
                for (const unsigned char* q = cursor; q + len <= regionEnd; ++q) {
                    size_t i = 0;
                    while (i < len && (wild[i] || q[i] == bytes[i])) ++i;
                    if (i == len) {
                        if (!firstHit) firstHit = q;
                        ++hits;
                    }
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) {
            }
        }
        cursor = regionEnd;
    }
    if (outMatchCount) *outMatchCount = hits;
    return const_cast<unsigned char*>(firstHit);
}

void* Api_AllocExecutable(unsigned long size, const void* nearHint)
{
    if (size == 0) return nullptr;
    if (nearHint) {
        // Try to land within +-2 GB (rel32 reach) by probing free regions around the hint, 64 KB aligned.
        const uintptr_t hint = reinterpret_cast<uintptr_t>(nearHint);
        constexpr uintptr_t kReach = 0x70000000;
        constexpr uintptr_t kStep = 0x10000;
        for (uintptr_t d = kStep; d < kReach; d += kStep * 16) {
            const uintptr_t candidates[2] = { hint + d, hint > d ? hint - d : 0 };
            for (uintptr_t c : candidates) {
                if (!c) continue;
                void* p = VirtualAlloc(reinterpret_cast<void*>(c & ~(kStep - 1)), size, MEM_RESERVE | MEM_COMMIT,
                                       PAGE_EXECUTE_READWRITE);
                if (p) return p;
            }
        }
    }
    return VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
}

void Api_FreeExecutable(void* addr)
{
    if (addr) VirtualFree(addr, 0, MEM_RELEASE);
}

const MW3NCP_CoreAPI* Api_GetCoreApi()
{
    return g_core.getCoreApi ? g_core.getCoreApi() : nullptr;
}

MW3NCP_PluginAPI g_api = {
    MW3NCP_PLUGIN_API_VERSION,
    &Api_InstallHook,
    &Api_RemoveHook,
    &Api_ReadMemory,
    &Api_WriteMemory,
    &Api_Log,
    &Api_GetGameWindow,
    &Api_GetGameModuleBase,
    &Api_SetTextGlyphColorOverride,
    &Api_WriteMemoryProtected,
    &Api_FindPattern,
    &Api_GetModule,
    &Api_EnableHook,
    &Api_AllocExecutable,
    &Api_FreeExecutable,
    &Api_GetCoreApi,
};

void TryLoadOnePlugin(const char* fullPath)
{
    HMODULE h = LoadLibraryExA(fullPath, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!h) {
        Log("[plugin-loader] LoadLibrary failed for \"%s\" (err=%lu)", fullPath, GetLastError());
        return;
    }
    auto init = reinterpret_cast<MW3NCP_PluginInitFn>(GetProcAddress(h, "MW3NCP_PluginInit"));
    if (!init) {
        Log("[plugin-loader] \"%s\" exports no MW3NCP_PluginInit -- not a plugin, unloading", fullPath);
        FreeLibrary(h);
        return;
    }
    // Checked before init: a plugin that could not be tracked would run with no shutdown call.
    if (g_pluginCount >= kMaxPlugins) {
        Log("[plugin-loader] \"%s\" not loaded -- %d plugins are already loaded (limit)", fullPath, kMaxPlugins);
        FreeLibrary(h);
        return;
    }
    Log("[plugin-loader] \"%s\" loaded, calling MW3NCP_PluginInit (host apiVersion=%u)", fullPath, MW3NCP_PLUGIN_API_VERSION);
    if (!init(&g_api)) {
        Log("[plugin-loader] \"%s\" rejected the host API -- unloading", fullPath);
        FreeLibrary(h);
        return;
    }
    RegisterEventModule(h);
    g_plugins[g_pluginCount] = h;
    g_shutdownFns[g_pluginCount] = reinterpret_cast<MW3NCP_PluginShutdownFn>(GetProcAddress(h, "MW3NCP_PluginShutdown"));
    ++g_pluginCount;
    Log("[plugin-loader] \"%s\" initialized", fullPath);
}

} // namespace

void RegisterEventModule(HMODULE module)
{
    if (!module || g_eventModuleCount >= kMaxEventModules) return;
    g_beforeFns[g_eventModuleCount] = reinterpret_cast<MW3NCP_OnBeforeDirect3DCreate9Fn>(
        GetProcAddress(module, "MW3NCP_OnBeforeDirect3DCreate9"));
    g_afterFns[g_eventModuleCount] = reinterpret_cast<MW3NCP_OnDirect3DCreate9Fn>(
        GetProcAddress(module, "MW3NCP_OnDirect3DCreate9"));
    if (g_beforeFns[g_eventModuleCount] || g_afterFns[g_eventModuleCount]) ++g_eventModuleCount;
}

void RaiseBeforeDirect3DCreate9()
{
    for (int i = 0; i < g_eventModuleCount; ++i) {
        if (g_beforeFns[i]) g_beforeFns[i]();
    }
}

void RaiseDirect3DCreate9(void* d3d9, int isEx)
{
    for (int i = 0; i < g_eventModuleCount; ++i) {
        if (g_afterFns[i]) g_afterFns[i](d3d9, isEx);
    }
}

void LoadPlugins()
{
    char configPath[MAX_PATH];
    sprintf_s(configPath, "%smw3ncp_config.ini", GameDir());
    const bool enabled = GetPrivateProfileIntA("Plugins", "Enabled", 0, configPath) != 0;

    char pattern[MAX_PATH];
    sprintf_s(pattern, "%splugins\\*.dll", GameDir());
    WIN32_FIND_DATAA fd = {};
    HANDLE find = FindFirstFileA(pattern, &fd);
    if (find == INVALID_HANDLE_VALUE) {
        Log("[plugin-loader] no plugins folder or no .dll files in it");
        return;
    }
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (_stricmp(fd.cFileName, kCorePluginFilename) == 0) continue;
        char fullPath[MAX_PATH];
        sprintf_s(fullPath, "%splugins\\%s", GameDir(), fd.cFileName);
        const GreenlitPlugin* greenlit = FindGreenlit(fd.cFileName);
        bool trusted = greenlit != nullptr;
        HANDLE hold = INVALID_HANDLE_VALUE;
        if (trusted && !VerifyFirstPartySignature(fullPath, &hold)) {
            Log("[plugin-loader] \"%s\" has a greenlit name but NO valid first-party signature -- treated as third-party%s", fd.cFileName,
                enabled ? "" : " and NOT loaded ([Plugins] Enabled=0)");
            trusted = false;
            greenlit = nullptr;
        }
        // Individual per-plugin toggle (default 1): lets a player turn off just this one greenlit
        // plugin while leaving the rest of the mod (and any other greenlit plugin) untouched --
        // e.g. [Plugins] NetcodeSecurityEnabled=0 to run the core mod without NSP's fixes.
        if (greenlit && GetPrivateProfileIntA("Plugins", greenlit->iniKey, 1, configPath) == 0) {
            Log("[plugin-loader] \"%s\" is greenlit but disabled via [Plugins] %s=0 -- not loaded",
                fd.cFileName, greenlit->iniKey);
            continue;
        }
        if (!trusted && !enabled) continue;
        if (trusted) Log("[plugin-loader] \"%s\" is greenlit and its first-party signature verified -- loading regardless of [Plugins] Enabled (%d)", fd.cFileName, enabled ? 1 : 0);
        TryLoadOnePlugin(fullPath);
        if (hold != INVALID_HANDLE_VALUE) CloseHandle(hold);
    } while (FindNextFileA(find, &fd));
    FindClose(find);
    Log("[plugin-loader] done -- %d plugin(s) loaded", g_pluginCount);
}

void UnloadPlugins()
{
    for (int i = 0; i < g_pluginCount; ++i) {
        if (g_shutdownFns[i]) g_shutdownFns[i]();
    }
    Api_SetTextGlyphColorOverride(nullptr);
}

} // namespace ncp_loader
