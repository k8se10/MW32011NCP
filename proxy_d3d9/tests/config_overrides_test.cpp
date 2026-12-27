// Offline test of temporary settings (config_overrides.cpp, and mod_config.cpp with them). No game needed; run by
// tools/run_offline_tests.bat. Works on a settings file of its own beside this program.
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <string>

#include "../src/config_overrides.h"
#include "../src/mod_config.h"
#include "../src/overlay_hud.h"
#include "../src/vanilla_settings_table.h"
#include "../src/vanilla_settings_sync.h"

// what mod_config.cpp needs of the rest of the mod
static int g_clc = 0, g_modals = 0;
void LogFromController(const char*) {}
void ShowOverlayMessage(const char*, unsigned long, OverlayAnimStyle) {}
void ShowOverlayMessageUntilDismissed(const char*, OverlayAnimStyle) { ++g_modals; }
void InvalidateTextTextureCachesOnConfigChange() {}
extern "C" bool TryGetClcStateX64(int* out) { *out = g_clc; return true; }
void WorkerHealthTick() {}
bool Controller_GetAutoDetectedGlyphStyle(GlyphStyle&) { return false; }
void GetVanillaSettingValueString(const VanillaSettingDef&, char* out, size_t size) { if (size) out[0] = 0; }
void SetVanillaSettingFromString(const VanillaSettingDef&, const char*) {}
void FrameBenchmark_AddHotReloadThreadMs(double) {}

extern "C" void CheckConfigHotReload();

static int g_failed = 0;
#define CHECK(x) do { if (!(x)) { ++g_failed; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

static std::string Whole(const std::string& path)
{
    std::string s;
    FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "rb") || !f) return s;
    for (int c; (c = fgetc(f)) != EOF;) s.push_back((char)c);
    fclose(f);
    return s;
}

int main()
{
    char at[MAX_PATH];
    GetModuleFileNameA(nullptr, at, MAX_PATH);
    *(strrchr(at, '\\') + 1) = '\0';
    if (GetFileAttributesA((std::string(at) + "iw5sp.exe").c_str()) != INVALID_FILE_ATTRIBUTES) { printf("not in the game's folder\n"); return 2; }
    const std::string ini = std::string(at) + "mw3ncp_config.ini";
    DeleteFileA(ini.c_str());
    DeleteFileA((std::string(at) + "mw32011ncptest.ini").c_str());
    LoadModConfig(); // writes a fresh one
    WritePrivateProfileStringA("Video", "MotionBlurEnabled", "0", ini.c_str());
    WritePrivateProfileStringA("Look", "SensitivityHorizontal", "310", ini.c_str());
    WritePrivateProfileStringA("Video", "SunShadowDetail", nullptr, ini.c_str()); // missing from the player's file
    LoadModConfig();
    WritePrivateProfileStringA(nullptr, nullptr, nullptr, ini.c_str()); // flush
    const std::string before = Whole(ini);
    const ModConfig own = g_modConfig;
    CHECK(own.lookDegreesPerSecondHorizontal == 310.0f);

    // what may not be changed
    CHECK(!ConfigOverrides_Set("Plugins", "NetcodeSecurityEnabled", "0"));
    CHECK(!ConfigOverrides_Set("plugins", "Enabled", "1"));
    CHECK(!ConfigOverrides_Set("Firewall", "Mode", "0"));
    CHECK(!ConfigOverrides_Set("Developer", "DiagnosticLogging", "1"));
    CHECK(!ConfigOverrides_Set("General", "CheckForUpdates", "0"));
    CHECK(!ConfigOverrides_Set("General", "ModZones", "1"));
    CHECK(!ConfigOverrides_Set("Video", "GraphicsApi", "LegacyD3D9"));
    CHECK(!ConfigOverrides_Set("Video", "MotionBlurEnabled", "1\n[Plugins]\nEnabled=1"));
    CHECK(!ConfigOverrides_Set("Video", "MotionBlurEnabled", std::string(400, '1').c_str()));
    CHECK(!ConfigOverrides_Set(nullptr, "x", "1") && !ConfigOverrides_Active());

    // in force after a tick, in memory only
    CHECK(ConfigOverrides_Set("Video", "MotionBlurEnabled", "1"));
    CHECK(ConfigOverrides_Set("video", "SunShadowDetail", "4"));
    CHECK(g_modConfig.motionBlurEnabled == own.motionBlurEnabled);
    CheckConfigHotReload();
    CHECK(g_modConfig.motionBlurEnabled && g_modConfig.sunShadowDetail == 4 && g_modConfig.lookDegreesPerSecondHorizontal == 310.0f);
    SaveModConfig(); // from the options, say: not now
    CHECK(Whole(ini) == before);

    // through a level and back in the main menu: the player's own again, the missing one too
    g_clc = 9;
    for (int i = 0; i < 5; ++i) { CheckConfigHotReload(); Sleep(10); }
    CHECK(ConfigOverrides_Active());
    g_clc = 0;
    CheckConfigHotReload();
    CHECK(ConfigOverrides_Active()); // not on the first glance: a level change passes through here too
    Sleep(1600);
    CheckConfigHotReload();
    CHECK(!ConfigOverrides_Active());
    CHECK(g_modConfig.motionBlurEnabled == own.motionBlurEnabled && g_modConfig.sunShadowDetail == own.sunShadowDetail);
    CHECK(memcmp(&g_modConfig, &own, sizeof(ModConfig)) == 0);
    CHECK(Whole(ini) == before);

    // taken back by hand
    CHECK(ConfigOverrides_Set("Video", "MotionBlurEnabled", "1"));
    CheckConfigHotReload();
    ConfigOverrides_Clear();
    CheckConfigHotReload();
    CHECK(g_modConfig.motionBlurEnabled == own.motionBlurEnabled && Whole(ini) == before);

    // no level within two minutes
    CHECK(ConfigOverrides_Set("Video", "MotionBlurEnabled", "1"));
    ConfigOverrides_Tick(false, 1000);
    ConfigOverrides_Tick(false, 120000);
    CHECK(ConfigOverrides_Active());
    ConfigOverrides_Tick(false, 121100);
    CHECK(!ConfigOverrides_Active());
    CheckConfigHotReload();
    CHECK(g_modConfig.motionBlurEnabled == own.motionBlurEnabled);

    // the player changes the file while they are in force: kept, and in force afterwards
    CHECK(ConfigOverrides_Set("Video", "MotionBlurEnabled", "1"));
    CheckConfigHotReload();
    WritePrivateProfileStringA("Look", "SensitivityHorizontal", "150", ini.c_str());
    ConfigOverrides_Clear();
    CheckConfigHotReload();
    CHECK(g_modConfig.lookDegreesPerSecondHorizontal == 150.0f && g_modConfig.motionBlurEnabled == own.motionBlurEnabled);

    int many = 0;
    for (int i = 0; i < 100; ++i) many += ConfigOverrides_Set("Video", ("Key" + std::to_string(i)).c_str(), "1");
    CHECK(many == 48);
    ConfigOverrides_Clear();
    // a wrong value in the player's file is reported when they change it, not whenever a plugin does something
    WritePrivateProfileStringA("Video", "MotionBlurEnabled", "banana", ini.c_str());
    g_modals = 0;
    LoadModConfig();
    const int reported = g_modals;
    CHECK(ConfigOverrides_Set("Video", "SunShadowDetail", "2"));
    CheckConfigHotReload();
    CHECK(reported == 1 && g_modals == 1);

    // Settings files of earlier releases: defaults that turned out wrong are put right, the player's own choices stay.
    const auto update = [&](int version, std::initializer_list<const char*> lines) {
        std::string text = "[Meta]\r\nConfigVersion=" + std::to_string(version) + "\r\n[Look]\r\nSensitivityHorizontal=310\r\n[Video]\r\nRayTracing=1\r\nLiveBlurStepCap=6\r\n";
        for (const char* l : lines) text += std::string(l) + "\r\n";
        FILE* f = nullptr;
        if (fopen_s(&f, ini.c_str(), "wb") == 0 && f) { fwrite(text.data(), 1, text.size(), f); fclose(f); }
        WritePrivateProfileStringA(nullptr, nullptr, nullptr, ini.c_str());
        g_modConfig = ModConfig{};
        LoadModConfig();
        const ModConfig first = g_modConfig;
        g_modConfig = ModConfig{};
        LoadModConfig(); // the next start reads what the update wrote
        CHECK(first.rayTracedSunShadows == g_modConfig.rayTracedSunShadows && first.skipRedundantShadowActivationX64 == g_modConfig.skipRedundantShadowActivationX64 && first.rayTracingBakedLightmaps == g_modConfig.rayTracingBakedLightmaps);
        const ModConfig& c = g_modConfig;
        CHECK(c.lookDegreesPerSecondHorizontal == 310.0f && c.rayTracingEnabled && c.liveBlurStepCapX64 == 6); // theirs
        CHECK(c.dropTextureCopies && c.engineGlyphs && c.nativeSettingsMenu && c.emotesEnabled && c.ncpCoreEnabled && c.netcodeSecurityEnabled); // new, on
        CHECK(c.skipRedundantConsoleFontInitX64 && c.skipRedundantOrchestratorExtraCallsX64 && c.framePacingEnabled && c.waitCoalescingEnabled && c.iwdReadAccelEnabled && c.pauseBlurStepCapX64 == 2); // fixes, on
    };
    update(63, { "RayTracedSunShadows=1", "RayTracingBakedLightmaps=0" }); // v0.0.5-x64, v0.0.6-x64
    CHECK(!g_modConfig.rayTracedSunShadows && g_modConfig.rayTracingBakedLightmaps);
    update(46, { "SkipRedundantShadowActivation=1", "SkipRedundantMasterSequencerReactivation=1" }); // v0.0.3-x64
    CHECK(!g_modConfig.skipRedundantShadowActivationX64 && !g_modConfig.skipRedundantMasterSequencerReactivationX64);
    update(48, { "SkipRedundantMasterSequencerReactivation=1" }); // v0.0.4-x64
    CHECK(!g_modConfig.skipRedundantMasterSequencerReactivationX64);
    update(99, { "RayTracedSunShadows=1" }); // set by the player since
    CHECK(g_modConfig.rayTracedSunShadows);

    DeleteFileA(ini.c_str());
    printf(g_failed ? "temporary settings tests: %d FAILED\n" : "temporary settings tests: all passed\n", g_failed);
    fflush(stdout);
    TerminateProcess(GetCurrentProcess(), g_failed ? 1 : 0); // the file watcher is still running
}
