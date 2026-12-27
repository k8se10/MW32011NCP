// See config_overrides.h.
#include "config_overrides.h"
#include <cstdlib>
#include <cstring>
#include <initializer_list>

namespace {
struct Entry { char section[32], key[64], value[128]; };
constexpr int kMost = 48;
constexpr DWORD kNoLevelMs = 120000, kLeftLevelMs = 1500;
SRWLOCK g_lock = SRWLOCK_INIT;
Entry g_entries[kMost];
int g_count = 0;
bool g_changed = false, g_wasInLevel = false;
DWORD g_since = 0; // of the first one, or of leaving the level; 0 = not counting

// What protects the player, decides what code runs, or is only read at launch stays the player's.
bool Allowed(const char* section, const char* key)
{
    for (const char* s : { "Plugins", "Firewall", "Developer", "State", "Updater", "Addons" }) if (_stricmp(section, s) == 0) return false;
    if (_stricmp(section, "General") == 0) {
        for (const char* k : { "ModZones", "CheckForUpdates", "DisableControllerInput", "ConfigVersion" }) if (_stricmp(key, k) == 0) return false;
    }
    for (const char* k : { "GraphicsApi", "PreferredGpuName" }) if (_stricmp(key, k) == 0) return false;
    return true;
}

const Entry* Find(const char* section, const char* key) // lock held
{
    for (int i = 0; i < g_count; ++i) {
        if (_stricmp(g_entries[i].section, section) == 0 && _stricmp(g_entries[i].key, key) == 0) return &g_entries[i];
    }
    return nullptr;
}
}  // namespace

bool ConfigOverrides_Set(const char* section, const char* key, const char* value)
{
    if (!section || !key || !value || !section[0] || !key[0] || strlen(section) >= sizeof(Entry::section) || strlen(key) >= sizeof(Entry::key) ||
        strlen(value) >= sizeof(Entry::value) || strpbrk(value, "\r\n") || !Allowed(section, key)) return false;
    bool ok = true;
    AcquireSRWLockExclusive(&g_lock);
    Entry* e = const_cast<Entry*>(Find(section, key));
    if (e && strcmp(e->value, value) == 0) { // said again: nothing to do
        ReleaseSRWLockExclusive(&g_lock);
        return true;
    }
    if (!e && g_count < kMost) {
        e = &g_entries[g_count++];
        strcpy_s(e->section, section);
        strcpy_s(e->key, key);
        if (g_count == 1) { g_wasInLevel = false; g_since = 0; }
    }
    if (e) { strcpy_s(e->value, value); g_changed = true; }
    else ok = false;
    ReleaseSRWLockExclusive(&g_lock);
    return ok;
}

void ConfigOverrides_Clear()
{
    AcquireSRWLockExclusive(&g_lock);
    if (g_count) { g_count = 0; g_changed = true; }
    ReleaseSRWLockExclusive(&g_lock);
}

bool ConfigOverrides_Active()
{
    AcquireSRWLockShared(&g_lock);
    const bool any = g_count > 0;
    ReleaseSRWLockShared(&g_lock);
    return any;
}

bool ConfigOverrides_TakeChanged()
{
    AcquireSRWLockExclusive(&g_lock);
    const bool changed = g_changed;
    g_changed = false;
    ReleaseSRWLockExclusive(&g_lock);
    return changed;
}

void ConfigOverrides_Tick(bool inLevel, DWORD nowMs)
{
    AcquireSRWLockExclusive(&g_lock);
    if (g_count == 0) {
        g_since = 0;
        g_wasInLevel = false;
    } else if (inLevel) {
        g_wasInLevel = true;
        g_since = 0;
    } else {
        if (g_since == 0) g_since = nowMs ? nowMs : 1;
        if (nowMs - g_since > (g_wasInLevel ? kLeftLevelMs : kNoLevelMs) && nowMs != g_since) {
            g_count = 0;
            g_changed = true;
            g_since = 0;
        }
    }
    ReleaseSRWLockExclusive(&g_lock);
}

DWORD ConfigOverrides_ReadString(const char* section, const char* key, const char* fallback, char* out, DWORD size, const char* path)
{
    if (section && key && out && size) {
        AcquireSRWLockShared(&g_lock);
        const Entry* e = Find(section, key);
        if (e) strncpy_s(out, size, e->value, _TRUNCATE);
        ReleaseSRWLockShared(&g_lock);
        if (e) return static_cast<DWORD>(strlen(out));
    }
    return GetPrivateProfileStringA(section, key, fallback, out, size, path);
}

UINT ConfigOverrides_ReadInt(const char* section, const char* key, INT fallback, const char* path)
{
    if (section && key) {
        AcquireSRWLockShared(&g_lock);
        const Entry* e = Find(section, key);
        const int value = e ? atoi(e->value) : 0;
        ReleaseSRWLockShared(&g_lock);
        if (e) return static_cast<UINT>(value);
    }
    return GetPrivateProfileIntA(section, key, fallback, path);
}
