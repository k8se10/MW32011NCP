// Standalone VI Emotes pose, XAudio2 audio, spatial ped-scanner & game-state engine
// for the Kerosene Addon (GTA VI 1.0.2.1, MinHook + ViceHook, zero VISE dependency).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace vi_pose {

using LogFn = void (*)(int level, const char* msg); // 0=INFO, 1=WARN, 2=ERROR

struct PlayOpts {
    bool from_loop = false;
    bool sync = false;
    bool keep_phase = false;
    bool is_player = true;
    bool fixed_facing = false;
    std::string sync_clip;
};

struct ProbeSample {
    float t = 0.0f;
    float ax = 0.0f, ay = 0.0f, az = 0.0f;
    float bx = 0.0f, by = 0.0f, bz = 0.0f;
    float sax = 0.0f, say = 0.0f, saz = 0.0f;
    float sbx = 0.0f, sby = 0.0f, sbz = 0.0f;
    float wax = 0.0f, way = 0.0f, waz = 0.0f;
    float wbx = 0.0f, wby = 0.0f, wbz = 0.0f;
};

struct ProbeResult {
    bool ready = false;
    int skel_a = 0;
    int skel_b = 0;
    float rmin_a = 0.0f, rmax_a = 0.0f;
    float rmin_b = 0.0f, rmax_b = 0.0f;
    std::vector<ProbeSample> pts;
};

struct Handle16 {
    uint64_t a = 0;
    uint64_t b = 0;
};

bool init(uintptr_t game_base,
          const std::vector<std::wstring>& poses_dirs,
          const std::wstring& ini_path,
          LogFn log_fn);
void shutdown();
bool is_ready();

// Call once per frame on the script/UI fiber; outputs stale NPC handles that need AI refresh.
void tick(double dt, std::vector<Handle16>* out_stale = nullptr);

bool play(Handle16 ped, const std::string& clip_name, const PlayOpts& opts);
void stop(Handle16 ped);
void stop_all();
void set_rate(Handle16 ped, float rate);
void set_hand_ik(Handle16 ped, int side, float dr, float df, float dz, float weight); // side: 0=L, 1=R, -1=both
void clear_hand_ik(Handle16 ped);
bool probe_contact(Handle16 ped_a, Handle16 ped_b, const char* bone_a, const char* bone_b,
                   float t0, float t1, int n_pts, ProbeResult& out);
void preload(const std::vector<std::string>& clip_names);
bool clip_exists(const std::string& clip_name);

// Fast in-process GTA VI spatial ped grid + entity pool scan (closest first, excludes player_ped).
void scan_peds(Handle16 player_ped, float cx, float cy, float cz, float radius, std::vector<Handle16>& out);

// XAudio2 gapless pause-aware music player + cached UI SFX player.
bool music_available();
bool music_play(const std::wstring& intro_wav, const std::wstring& loop_wav, bool should_loop, float volume);
void music_set_volume(float volume);
void music_stop();
void set_external_paused(bool paused);
void sfx_play(const std::wstring& wav_path, float volume);

bool is_paused();
bool is_shop_open();
int active_slot_count();

// Universal 28-hook mod-menu input gate (silences Kerosene menu, Menyoo, vise-menu, ViceHook, etc.
// while the emote wheel is open + post-close release grace; never blocks GTA VI or VIEmotes.asi).
void set_wheel_gate(bool open, bool hold = false);
void set_wheel_gate_hold(bool hold);

// Live gamepad state decoded directly from HID reports (DS4 USB/BT, DualSense USB/BT, Switch Pro)
// BEFORE InputGate neutralizes them for other mods — stays 100% live while wheel is open!
struct SniffedPad {
    bool active = false;
    bool dleft = false;
    bool a = false, b = false, x = false, y = false;
    bool lb = false, rb = false, lt = false, rt = false;
    float lx = 0.0f, ly = 0.0f;
    float rx = 0.0f, ry = 0.0f;
};
bool get_sniffed_pad(SniffedPad& out);

} // namespace vi_pose
