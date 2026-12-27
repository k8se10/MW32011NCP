// VIEmotes.asi - Standalone VI Emotes Addon for Kerosene (Addon API 1.3, GTA VI 1.0.2.1)
//
// Exports kerosene_addon_manifest, kerosene_addon_info, kerosene_addon_init, kerosene_addon_shutdown.
// Works on any GTA VI PC translation layer running Kerosene + ViceHook (no VISE required).
// Safely detects if VISE's vi-emotes-pose.asi is already loaded in the same process to prevent double-hooking.

#include "../third_party/kerosene_addon.h"
#include "../third_party/vicehook/main.h"
#include "emote_runtime.hpp"
#include "pose_engine.hpp"
#include "wheel_hud.hpp"

#include <windows.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#define VI_ADDON_ID      "io.github.vi-emotes"
#define VI_ADDON_NAME    "VI Emotes"
#define VI_ADDON_VERSION "2.0.1"

KEROSENE_ADDON_MANIFEST(VI_ADDON_ID, VI_ADDON_NAME, VI_ADDON_VERSION, 3);
KEROSENE_ADDON_REQUIRES("kerosene >= 0.13.5");

namespace {

const KeroseneApiV1* g_api = nullptr;
bool g_yielded_to_vise = false;
KeroItem g_party_toggle_item = 0;
KeroHotkey g_hk_wheel = 0;
KeroHotkey g_hk_stop = 0;
KeroHotkey g_hk_party = 0;
int32_t g_sub_effects = 0;
int32_t g_sub_died = 0;

void pose_log_bridge(int level, const char* msg)
{
    if (!g_api || !g_api->log || !msg) return;
    g_api->log(g_api->context, level, msg);
}

std::wstring utf8_to_wide(const char* s)
{
    if (!s || !*s) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (n <= 1) return {};
    std::wstring w(static_cast<size_t>(n - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n - 1);
    return w;
}

bool dir_exists_w(const std::wstring& p)
{
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

vi_rt::AssetPaths resolve_asset_paths(const KeroseneApiV1* api)
{
    vi_rt::AssetPaths ap{};
    char ddir[MAX_PATH * 2]{};
    if (api && KEROSENE_API_HAS(api, get_data_dir) && api->get_data_dir(api->context, ddir, sizeof(ddir)) == KEROSENE_OK)
        ap.data_dir = utf8_to_wide(ddir);

    // Module path: <root>\mods\VIEmotes.asi or <root>\plugins\VIEmotes.asi
    HMODULE self = nullptr;
    wchar_t mpath[MAX_PATH]{};
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&resolve_asset_paths), &self);
    GetModuleFileNameW(self, mpath, MAX_PATH);
    std::wstring mods_dir(mpath);
    const size_t sl1 = mods_dir.find_last_of(L"\\/");
    if (sl1 != std::wstring::npos) mods_dir.resize(sl1 + 1);
    std::wstring root_dir = mods_dir;
    if (!root_dir.empty()) root_dir.pop_back();
    const size_t sl2 = root_dir.find_last_of(L"\\/");
    if (sl2 != std::wstring::npos) root_dir.resize(sl2 + 1);

    // Priority order for assets (poses, rdr, ui):
    // 1. Standalone Kerosene addon data dir: <mods>/Kerosene/addons/io.github.vi-emotes/
    // 2. Sibling folder beside VIEmotes.asi: <mods>/VIEmotes/
    // 3. Shared VISE asset folder (avoids duplicating 561 MB when both exist): <root>/scripts/vi_emotes/
    const std::vector<std::wstring> candidates = {
        ap.data_dir,
        mods_dir + L"VIEmotes\\",
        root_dir + L"scripts\\vi_emotes\\",
    };
    ap.asset_root = ap.data_dir;
    for (const auto& cand : candidates) {
        if (!cand.empty() && dir_exists_w(cand + L"poses")) {
            ap.asset_root = cand;
            break;
        }
    }
    ap.poses_dir = ap.asset_root + L"poses\\";
    ap.rdr_dir = ap.asset_root + L"rdr\\";
    ap.ui_dir = ap.asset_root + L"ui\\";
    ap.ini_path = ap.data_dir + L"vi-emotes-pose.ini";
    return ap;
}

// ---- Kerosene callbacks -------------------------------------------------------------------------

void KEROSENE_CALL on_tick(void*, double dt)
{
    if (g_yielded_to_vise) return;
    vi_wheel::tick(dt);
    vi_rt::tick(dt, vi_wheel::is_open());
    if (g_party_toggle_item && g_api)
        g_api->item_set_toggle(g_api->context, g_party_toggle_item, vi_rt::is_party_on() ? 1 : 0);
}

void KEROSENE_CALL on_effects_off(void*, const KeroEventV1*)
{
    if (g_yielded_to_vise) return;
    vi_rt::set_party_mode(false);
    vi_rt::stop_emote(true);
}

void KEROSENE_CALL on_player_died(void*, const KeroEventV1*)
{
    if (g_yielded_to_vise) return;
    vi_rt::stop_emote(false);
}

void KEROSENE_CALL on_hk_wheel(void*, KeroHotkey, uint32_t ev)
{
    if (g_yielded_to_vise) return;
    if (ev == KEROSENE_HOTKEY_DOWN) vi_wheel::set_hotkey_open(true);
    else if (ev == KEROSENE_HOTKEY_UP) vi_wheel::set_hotkey_open(false);
}

void KEROSENE_CALL on_hk_stop(void*, KeroHotkey, uint32_t ev)
{
    if (!g_yielded_to_vise && ev == KEROSENE_HOTKEY_DOWN) vi_rt::stop_emote(true);
}

void KEROSENE_CALL on_hk_party(void*, KeroHotkey, uint32_t ev)
{
    if (!g_yielded_to_vise && ev == KEROSENE_HOTKEY_DOWN) vi_rt::toggle_party_mode();
}

void KEROSENE_CALL on_play_emote(void* user)
{
    const int idx = static_cast<int>(reinterpret_cast<intptr_t>(user));
    vi_rt::play_emote(idx);
}

void KEROSENE_CALL on_stop_emote(void*) { vi_rt::stop_emote(true); }
void KEROSENE_CALL on_reset(void*) { vi_rt::reset_unstuck(); }
void KEROSENE_CALL on_party(void*, int32_t v) { vi_rt::set_party_mode(v != 0); }
void KEROSENE_CALL on_party_auto(void*, int32_t v) { vi_rt::settings().party_auto = v != 0; }
void KEROSENE_CALL on_party_rad(void*, int32_t v) { vi_rt::settings().party_radius = v; }
void KEROSENE_CALL on_party_max(void*, int32_t v) { vi_rt::settings().party_max = v; }
void KEROSENE_CALL on_lock_rot(void*, int32_t v) { vi_rt::settings().lock_rotation = v != 0; }
void KEROSENE_CALL on_cancel_mv(void*, int32_t v) { vi_rt::settings().cancel_on_move = v != 0; }
void KEROSENE_CALL on_slow_wheel(void*, int32_t v) { vi_rt::settings().slow_wheel = v != 0; }
void KEROSENE_CALL on_show_hud(void*, int32_t v) { vi_rt::settings().show_hud = v != 0; }
void KEROSENE_CALL on_music_en(void*, int32_t v) { vi_rt::settings().music_enabled = v != 0; vi_rt::apply_music_volume(); }
void KEROSENE_CALL on_music_vol(void*, float v) { vi_rt::settings().music_volume = v; vi_rt::apply_music_volume(); }
void KEROSENE_CALL on_wheel_sfx(void*, int32_t v) { vi_rt::settings().wheel_sfx = v != 0; }
void KEROSENE_CALL on_classic(void*, int32_t v) { vi_rt::settings().classic_wheel = v != 0; }
void KEROSENE_CALL on_scale(void*, float v) { vi_rt::settings().wheel_scale = v; }
void KEROSENE_CALL on_bumpers(void*, int32_t v) { vi_rt::settings().bumpers_page = v != 0; }
void KEROSENE_CALL on_quick_tap(void*, int32_t v) { vi_rt::settings().quick_tap_emote = v != 0; }
void KEROSENE_CALL on_in_veh(void*, int32_t v) { vi_rt::settings().wheel_in_vehicle = v != 0; }
void KEROSENE_CALL on_block_cam(void*, int32_t v) { vi_rt::settings().block_scripted_cam = v != 0; }
void KEROSENE_CALL on_wait_toast(void*, int32_t v) { vi_rt::settings().group_wait_toast = v != 0; }
void KEROSENE_CALL on_party_toast(void*, int32_t v) { vi_rt::settings().party_group_toast = v != 0; }

void KEROSENE_CALL info_status(void*, char* out, uint32_t cap)
{
    if (g_yielded_to_vise) {
        std::snprintf(out, cap, "Yielded (VISE active)");
        return;
    }
    const int idx = vi_rt::current_emote_idx();
    const auto& cat = vi_rt::catalog();
    if (idx >= 0 && idx < static_cast<int>(cat.size())) {
        std::snprintf(out, cap, "%s (%d slots)", cat[static_cast<size_t>(idx)].label.c_str(), vi_pose::active_slot_count());
    } else {
        std::snprintf(out, cap, "Idle (%zu emotes)", cat.size());
    }
}

void KEROSENE_CALL info_party(void*, char* out, uint32_t cap)
{
    std::snprintf(out, cap, "%s (%d guests, %d partners)",
                  vi_rt::is_party_on() ? "ON" : "OFF", vi_rt::party_guest_count(), vi_rt::group_partner_count());
}

void build_menu(const KeroseneApiV1* api)
{
    void* c = api->context;
    const KeroMenu root = api->menu_create(c, VI_ADDON_NAME);
    if (g_yielded_to_vise) {
        api->add_info(c, root, "Status", "vi-emotes-pose.asi (VISE) is loaded in the same process. Remove it to run standalone Kerosene mode.",
                      &info_status, nullptr);
        return;
    }

    api->add_action(c, root, "Stop Emote", "Stops the current emote and releases partners/guests.", &on_stop_emote, nullptr);
    api->add_action(c, root, "Reset / Unstuck", "Force-clears pose hooks, tasks, and props.", &on_reset, nullptr);
    g_party_toggle_item = api->add_toggle(c, root, "Party Mode (NPC Sync)", "Nearby NPCs dance in sync with your solo emote.", 0, &on_party, nullptr);
    api->item_set_saved(c, g_party_toggle_item, 1);

    // Group Emotes quick page
    const KeroMenu grp_page = api->menu_create(c, "Group Emotes");
    api->add_link(c, root, "Group Emotes", "Multi-player synced emotes (Jason/Lucia calibrated + generic NPCs).", grp_page);
    const auto& cat = vi_rt::catalog();
    for (size_t i = 0; i < cat.size(); ++i) {
        if (cat[i].group.empty()) continue;
        char lbl[96];
        std::snprintf(lbl, sizeof(lbl), "%s (%zuP)", cat[i].label.c_str(), cat[i].group.size() + 1);
        api->add_action(c, grp_page, lbl, "Play group emote.", &on_play_emote, reinterpret_cast<void*>(static_cast<intptr_t>(i)));
    }

    // Browse Emotes (custom .vian emotes only, paginated cleanly under Kerosene limits)
    const KeroMenu browse = api->menu_create(c, "Browse Emotes");
    api->add_link(c, root, "Browse All Emotes", "Play any custom emote directly from the menu.", browse);
    std::vector<size_t> custom_ids;
    for (size_t i = 0; i < cat.size(); ++i) {
        if (!cat[i].pose.empty()) custom_ids.push_back(i);
    }
    constexpr size_t kPerPage = 60;
    for (size_t off = 0; off < custom_ids.size(); off += kPerPage) {
        const size_t end = std::min(off + kPerPage, custom_ids.size());
        char ptitle[64];
        std::snprintf(ptitle, sizeof(ptitle), "Emotes %zu-%zu", off + 1, end);
        const KeroMenu p = api->menu_create(c, ptitle);
        api->add_link(c, browse, ptitle, "Custom emotes with synced music.", p);
        for (size_t k = off; k < end; ++k) {
            const size_t idx = custom_ids[k];
            const auto& e = cat[idx];
            char lbl[96];
            std::snprintf(lbl, sizeof(lbl), "%s%s%s", e.label.c_str(),
                          e.walk ? " [WALK]" : (!e.group.empty() ? " [GROUP]" : ""),
                          e.is_experimental ? " [EXP]" : "");
            const KeroItem it = api->add_action(c, p, lbl, "Play emote.", &on_play_emote,
                                                reinterpret_cast<void*>(static_cast<intptr_t>(idx)));
            if (e.is_experimental) api->item_set_badge(c, it, KEROSENE_BADGE_EXP);
        }
    }

    // Settings page (1:1 VISE parity, all saved via item_set_saved)
    const KeroMenu st = api->menu_create(c, "Settings");
    api->add_link(c, root, "Settings", "Wheel, audio, rotation/movement, party mode, and cutscene/shop guards.", st);
    auto save = [&](KeroItem it) { if (it) api->item_set_saved(c, it, 1); };
    save(api->add_toggle(c, st, "Lock Character Rotation", "Keep character facing where the emote started when turning camera.", 1, &on_lock_rot, nullptr));
    save(api->add_toggle(c, st, "Movement Cancels Emote", "Walking cancels stationary emotes and drives traversal emotes.", 1, &on_cancel_mv, nullptr));
    save(api->add_toggle(c, st, "Emote Music", "Play synced XAudio2 emote music.", 1, &on_music_en, nullptr));
    save(api->add_float(c, st, "Music Volume", "Volume of emote music (0.25 to 2.0).", 1.0f, 0.25f, 2.0f, 0.05f, "%.2f", &on_music_vol, nullptr));
    save(api->add_toggle(c, st, "Wheel SFX", "Play Fortnite UI open/tick/select sounds.", 1, &on_wheel_sfx, nullptr));
    save(api->add_toggle(c, st, "Wheel Slow Motion", "Slow down game time while the emote wheel is open.", 0, &on_slow_wheel, nullptr));
    save(api->add_toggle(c, st, "Show Status Banner", "Show bottom status pill with active emote and dancing NPC count.", 0, &on_show_hud, nullptr));
    save(api->add_toggle(c, st, "Classic RDR2 Wheel", "Use the classic RDR2 wheel instead of the Fortnite wheel.", 0, &on_classic, nullptr));
    save(api->add_float(c, st, "Wheel Scale", "Scale of the emote wheel HUD.", 1.0f, 0.7f, 1.4f, 0.05f, "x%.2f", &on_scale, nullptr));
    save(api->add_toggle(c, st, "Bumpers Switch Pages (L1/R1)", "Off uses triggers (L2/R2) to switch pages.", 1, &on_bumpers, nullptr));
    save(api->add_toggle(c, st, "Quick-Tap Emote", "Short tap D-Pad Left stops or replays your last emote.", 0, &on_quick_tap, nullptr));
    save(api->add_toggle(c, st, "Allow Wheel in Vehicle", "Permit opening the emote wheel while inside a vehicle.", 0, &on_in_veh, nullptr));
    save(api->add_toggle(c, st, "Block Wheel in Cutscenes & Scripted Cams", "Prevents opening the wheel during cutscenes, shops, and scripted cameras.", 1, &on_block_cam, nullptr));
    save(api->add_toggle(c, st, "Group Waiting Toast", "Show toast while waiting for a nearby partner.", 0, &on_wait_toast, nullptr));
    save(api->add_toggle(c, st, "Party Off Toast", "Show toast when Party Mode disables for a group emote.", 0, &on_party_toast, nullptr));
    save(api->add_toggle(c, st, "Party Mode Auto-Sync", "Nearby NPCs automatically join in when you dance.", 0, &on_party_auto, nullptr));
    save(api->add_int(c, st, "Party Radius", "NPC recruitment radius in metres.", 500, 10, 500, 25, "%d m", &on_party_rad, nullptr));
    save(api->add_int(c, st, "Party Max NPCs", "Maximum synced NPCs in Party Mode.", 500, 1, 500, 25, "%d NPCs", &on_party_max, nullptr));

    // Hotkeys page
    if (KEROSENE_API_HAS(api, register_hotkey)) {
        const KeroMenu hk = api->menu_create(c, "Hotkeys");
        api->add_link(c, root, "Hotkeys", "Customize keyboard and controller hotkeys.", hk);
        if (g_hk_wheel) api->add_hotkey_row(c, hk, g_hk_wheel);
        if (g_hk_stop) api->add_hotkey_row(c, hk, g_hk_stop);
        if (g_hk_party) api->add_hotkey_row(c, hk, g_hk_party);
    }

    api->add_header(c, root, "Status");
    api->add_info(c, root, "Active", "Current emote & posed skeleton slots.", &info_status, nullptr);
    api->add_info(c, root, "Party / Group", "Active NPC sync and group partner count.", &info_party, nullptr);
}

} // namespace

extern "C" {

KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_info(KeroseneAddonInfoV1* out)
{
    if (!out) return KEROSENE_BAD_ARG;
    out->abi_major = KEROSENE_ADDON_ABI_MAJOR;
    out->abi_minor = 3u;
    out->flags = 0;
    std::snprintf(out->id, sizeof(out->id), "%s", VI_ADDON_ID);
    std::snprintf(out->name, sizeof(out->name), "%s", VI_ADDON_NAME);
    std::snprintf(out->version, sizeof(out->version), "%s", VI_ADDON_VERSION);
    return KEROSENE_OK;
}

KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_init(const KeroseneApiV1* api)
{
    if (!api || api->abi_major != KEROSENE_ADDON_ABI_MAJOR || api->abi_minor < 3u)
        return KEROSENE_UNSUPPORTED_ABI;
    g_api = api;
    g_yielded_to_vise = false;

    // Coexistence guard: if VISE's vi-emotes-pose.asi is already loaded in the same process,
    // yield cleanly instead of installing duplicate RVA hooks.
    if (GetModuleHandleW(L"vi-emotes-pose.asi") != nullptr) {
        g_yielded_to_vise = true;
        api->log(api->context, KEROSENE_LOG_INFO,
                 "VI Emotes (Kerosene): vi-emotes-pose.asi (VISE) is already loaded — yielding cleanly to avoid duplicate hooks.");
        build_menu(api);
        return KEROSENE_OK;
    }

    const auto ap = resolve_asset_paths(api);
    const uintptr_t game_base = reinterpret_cast<uintptr_t>(getGameBase());
    const std::vector<std::wstring> pose_dirs = {ap.poses_dir, ap.asset_root + L"fortnite\\poses\\"};
    if (!vi_pose::init(game_base, pose_dirs, ap.ini_path, &pose_log_bridge)) {
        api->log(api->context, KEROSENE_LOG_ERROR, "VI Emotes: failed to initialize pose engine on this game build.");
        return KEROSENE_ERROR;
    }

    vi_rt::init(api, ap);
    vi_wheel::init(api);

    // Register rebindable Kerosene hotkeys (D-Pad Left hold is handled directly by wheel_hud via pad_state)
    if (KEROSENE_API_HAS(api, register_hotkey)) {
        KeroHotkeyDescV1 dw = {sizeof(dw)};
        dw.id = "open_wheel";
        dw.name = "Emote Wheel (Hold)";
        dw.description = "Hold to open the radial emote wheel (or hold D-Pad Left on controller).";
        dw.key = 'B';
        dw.flags = KEROSENE_HOTKEY_RELEASE | KEROSENE_HOTKEY_KEEP_FROM_GAME;
        dw.callback = &on_hk_wheel;
        g_hk_wheel = api->register_hotkey(api->context, &dw);

        KeroHotkeyDescV1 ds = {sizeof(ds)};
        ds.id = "stop_emote";
        ds.name = "Stop Emote";
        ds.description = "Immediately stop the active emote.";
        ds.key = 'X';
        ds.mods = KEROSENE_MOD_CTRL;
        ds.flags = KEROSENE_HOTKEY_OFF_BY_DEFAULT;
        ds.callback = &on_hk_stop;
        g_hk_stop = api->register_hotkey(api->context, &ds);

        KeroHotkeyDescV1 dp = {sizeof(dp)};
        dp.id = "party_mode";
        dp.name = "Toggle Party Mode";
        dp.description = "Toggle NPC Sync / Party Mode.";
        dp.key = 'P';
        dp.flags = KEROSENE_HOTKEY_OFF_BY_DEFAULT;
        dp.callback = &on_hk_party;
        g_hk_party = api->register_hotkey(api->context, &dp);
    }

    build_menu(api);
    api->register_tick(api->context, &on_tick, nullptr);
    if (KEROSENE_API_HAS(api, subscribe)) {
        g_sub_effects = api->subscribe(api->context, KEROSENE_EVENT_EFFECTS_OFF, &on_effects_off, nullptr);
        g_sub_died = api->subscribe(api->context, KEROSENE_EVENT_PLAYER_DIED, &on_player_died, nullptr);
    }
    api->log(api->context, KEROSENE_LOG_INFO, "VI Emotes v" VI_ADDON_VERSION " ready (standalone Kerosene Addon API 1.3)");
    return KEROSENE_OK;
}

KEROSENE_EXPORT void KEROSENE_CALL kerosene_addon_shutdown(void)
{
    if (g_api && !g_yielded_to_vise) {
        if (g_sub_effects) { g_api->unsubscribe(g_api->context, g_sub_effects); g_sub_effects = 0; }
        if (g_sub_died) { g_api->unsubscribe(g_api->context, g_sub_died); g_sub_died = 0; }
        g_api->register_tick(g_api->context, nullptr, nullptr);
        vi_wheel::shutdown();
        vi_rt::shutdown();
        vi_pose::shutdown();
    }
    g_party_toggle_item = 0;
    g_hk_wheel = g_hk_stop = g_hk_party = 0;
    g_yielded_to_vise = false;
    g_api = nullptr;
}

} // extern "C"
