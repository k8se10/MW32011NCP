// VI Emotes gameplay runtime for Kerosene Addon (1:1 parity with VISE vi_emotes.luau):
// - Solo & traversal emotes (exact prime_walk / tick_walk / do_walk / rotation lock)
// - Full idle-stance & IK blocking (PCF_BlockFidgets 739, PCF_IgnorePlayWaitStancesInPlace 903,
//   per-frame ambient/base/gesture block, Arm/Head/LookAt IK disable)
// - Group emotes (terrain grounding, Jason/Lucia JL_FIXED, reach-aware multi-keyframe 3D arm IK, group_fill)
// - Party Mode / NPC Sync (spatial grid + pool scan, full guest lock/enforce, seamless switching)
// - Office Chariot experimental prop (player + party guests, exact thigh tracking & ground alignment)
#pragma once

#include "../third_party/kerosene_addon.h"
#include "../third_party/vicehook/types.h"
#include "emote_catalog_data.hpp"
#include "pose_engine.hpp"

#include <string>
#include <vector>

namespace vi_rt {

struct Settings {
    bool music_enabled = true;
    float music_volume = 1.0f;       // 0.25 .. 2.0 (exact VISE default)
    bool wheel_sfx = true;
    bool party_mode = false;
    bool party_auto = false;
    int party_radius = 500;          // 10 .. 500 m (exact VISE default)
    int party_max = 500;             // 1 .. 500 NPCs (exact VISE default)
    bool cancel_on_move = true;
    bool lock_rotation = true;
    bool slow_wheel = false;
    bool show_hud = false;
    bool wheel_in_vehicle = false;
    bool block_scripted_cam = true;
    bool quick_tap_emote = false;
    bool group_wait_toast = false;
    bool party_group_toast = false;
    bool classic_wheel = false;
    bool bumpers_page = true;
    float wheel_scale = 1.0f;
};

struct WheelPage {
    std::string title;
    std::vector<int> emote_indices; // indices into catalog() (up to 8 per page)
};

struct AssetPaths {
    std::wstring data_dir;      // Kerosene\addons\io.github.vi-emotes\ (for saved files)
    std::wstring asset_root;    // folder containing poses\, rdr\, ui\ (addon dir or fallback scripts\vi_emotes\)
    std::wstring poses_dir;
    std::wstring rdr_dir;
    std::wstring ui_dir;
    std::wstring ini_path;
};

struct ToastState {
    std::string text;
    double until_t = 0.0;
};

bool init(const KeroseneApiV1* api, const AssetPaths& paths);
void shutdown();

Settings& settings();
const AssetPaths& paths();
const std::vector<vi_cat::EmoteDef>& catalog();
const std::vector<WheelPage>& wheel_pages();
void rebuild_wheel_pages();

// Playback & state
void play_emote(int catalog_idx, bool from_sync = false);
void play_last_or_first();
void stop_emote(bool everyone = false);
void reset_unstuck();
void toggle_party_mode();
void set_party_mode(bool on);
void apply_music_volume();

int current_emote_idx();
bool is_emoting();
bool is_walking();
bool is_party_on();
int party_guest_count();
int group_partner_count();
double clock_now();
bool is_in_pause_grace();
bool is_wheel_blocked();

void show_toast(const std::string& msg, double duration_s = 2.6);
const ToastState& toast();
void play_ui_sfx(const char* name); // "open", "close", "tick", "select"

// Per-frame tick called from Kerosene UI fiber
void tick(double dt, bool wheel_open);

// Utility: resolve icon file path (UTF-8) for an emote, empty if none
std::string emote_icon_path_utf8(int catalog_idx);

} // namespace vi_rt
