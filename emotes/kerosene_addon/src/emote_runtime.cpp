// VI Emotes gameplay runtime for Kerosene Addon — clean 1:1 port of VISE vi_emotes.luau.
#include "emote_runtime.hpp"
#include "vi_natives.hpp"
#include "wheel_hud.hpp"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

namespace vi_rt {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 2.0f * kPi;
constexpr float kDeg2Rad = kPi / 180.0f;
constexpr float kRad2Deg = 180.0f / kPi;
constexpr float kWalkSpeed = 1.4f; // exact VISE WALK_SPEED (metres/sec of GTA walk at move rate 1)
constexpr float kGroupRadius = 3.0f;
constexpr double kRescanInterval = 1.0;

// Persistent GTA VI ePedScriptConfigFlags that suppress standing idle stances & fidgets:
// 739 = PCF_BlockFidgets, 903 = PCF_IgnorePlayWaitStancesInPlace
constexpr int kIdleCfgFlags[2] = {739, 903};

const KeroseneApiV1* g_api = nullptr;
AssetPaths g_paths{};
Settings g_cfg{};
std::vector<vi_cat::EmoteDef> g_catalog;
std::vector<WheelPage> g_pages;
ToastState g_toast{};

double g_clock = 0.0;
double g_check_t = 0.0;
double g_recruit_t = 0.0;
double g_resume_grace_t = 0.0;

int g_current_idx = -1;
int g_last_idx = 0;
int g_sync_emote_idx = -1;
double g_current_t = 0.0;
int g_start_health = 0;
bool g_has_start_health = false;

// Traversal walk state (exact prime_walk / tick_walk / do_walk parity)
bool g_walking = false;
bool g_walk_primed = false;
float g_walk_mbr = 1.0f;
float g_walk_rate_ov = 1.0f;
double g_move_t = 0.0;
double g_still_t = 0.0;

// Idle stance config flag backup (restored on stop/reset/ped-switch)
Ped g_idle_cfg_ped{};
bool g_idle_cfg_prev[2]{false, false};

// Rotation lock state (exact hold_rotation / release_rotation parity)
Ped g_rot_task_ped{};
Ped g_heading_ped{};
float g_heading_lock = 0.0f;
bool g_has_heading_lock = false;

// Group emote state
bool g_group_waiting = false;
double g_group_wait_at = 0.0;
double g_group_fill_at = 0.0;
std::string g_group_player_clip;
std::string g_group_jl_dir;

struct EntityKey {
    uint64_t a = 0, b = 0;
    bool operator==(const EntityKey& o) const { return a == o.a && b == o.b; }
};
struct EntityKeyHash {
    size_t operator()(const EntityKey& k) const { return static_cast<size_t>(k.a ^ (k.b * 0x9E3779B97F4A7C15ULL)); }
};

inline EntityKey key_of(Entity e) { return {e.a, e.b}; }
inline vi_pose::Handle16 pose_h(Entity e) { return {e.a, e.b}; }
inline Entity from_pose_h(vi_pose::Handle16 h) { return {h.a, h.b}; }

inline float wrap_pi(float a)
{
    a = std::fmod(a + kPi, kTwoPi);
    if (a < 0.0f) a += kTwoPi;
    return a - kPi;
}

inline float wrap_2pi(float a)
{
    a = std::fmod(a, kTwoPi);
    if (a < 0.0f) a += kTwoPi;
    return a;
}

void klog(int lvl, const char* fmt, ...)
{
    if (!g_api || !g_api->log) return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    g_api->log(g_api->context, lvl, buf);
}

std::string wide_to_utf8(const std::wstring& w)
{
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring utf8_to_wide(const std::string& s)
{
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

bool file_exists_w(const std::wstring& p)
{
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

// ---- Core Ped / Idle-Block / Rotation / Walk Helpers (1:1 vi_emotes.luau) -----------------------

bool can_emote(Ped h)
{
    return vi_nat::entity_exists(h) &&
           !vi_nat::is_entity_dead(h) &&
           !vi_nat::is_ped_in_vehicle(h, false) &&
           !vi_nat::is_ped_ragdoll(h) &&
           !vi_nat::is_ped_falling(h) &&
           !vi_nat::is_ped_swimming(h) &&
           !vi_nat::is_entity_in_air(h) &&
           !vi_nat::is_ped_climbing(h) &&
           !vi_nat::is_ped_climbing_ladder(h);
}

bool is_ped_busy(Ped h)
{
    return vi_nat::is_ped_melee(h) ||
           vi_nat::is_ped_shooting(h) ||
           vi_nat::is_ped_jumping(h) ||
           vi_nat::is_ped_climbing(h);
}

bool level_upright(Ped h)
{
    const Vector3 r = vi_nat::entity_rotation(h, 2);
    if (std::fabs(r.x) > 0.08f || std::fabs(r.y) > 0.08f) {
        vi_nat::set_entity_heading(h, vi_nat::entity_heading(h));
        return true;
    }
    return false;
}

bool is_attached_blocking(Ped h)
{
    return vi_nat::is_entity_attached_veh(h) || vi_nat::is_entity_attached_ped(h);
}

bool is_in_scenario(Ped h)
{
    return vi_nat::is_ped_using_scenario(h) || vi_nat::is_ped_active_in_scenario(h);
}

bool can_recruit_guest(Ped h)
{
    if (!vi_nat::entity_exists(h) ||
        vi_nat::is_entity_dead(h) ||
        vi_nat::is_ped_in_vehicle(h, false) ||
        is_attached_blocking(h) ||
        vi_nat::is_ped_ragdoll(h) ||
        vi_nat::is_ped_falling(h) ||
        vi_nat::is_ped_swimming(h) ||
        vi_nat::is_ped_climbing(h) ||
        vi_nat::is_ped_climbing_ladder(h))
        return false;
    if (vi_nat::is_entity_attached_obj(h) || is_in_scenario(h))
        return true;
    return !vi_nat::is_entity_in_air(h);
}

void idle_cfg_restore()
{
    const Ped h = g_idle_cfg_ped;
    g_idle_cfg_ped = {};
    if (h.valid() && vi_nat::entity_exists(h)) {
        for (int i = 0; i < 2; ++i)
            vi_nat::set_ped_config_flag(h, kIdleCfgFlags[i], g_idle_cfg_prev[i]);
    }
}

void idle_cfg_hold(Ped h)
{
    if (g_idle_cfg_ped != h) {
        idle_cfg_restore();
        g_idle_cfg_ped = h;
        for (int i = 0; i < 2; ++i)
            g_idle_cfg_prev[i] = vi_nat::get_ped_config_flag(h, kIdleCfgFlags[i]);
    }
    for (int i = 0; i < 2; ++i)
        vi_nat::set_ped_config_flag(h, kIdleCfgFlags[i], true);
}

void clear_walk(Ped ped)
{
    if (ped.valid() && vi_nat::entity_exists(ped)) {
        vi_nat::clear_ped_max_mbr(ped);
        vi_nat::clear_ped_move_rate(ped);
        vi_nat::set_ped_move_rate(ped, 1.0f);
    }
    g_walk_primed = false;
    g_walk_mbr = 1.0f;
    g_walk_rate_ov = 1.0f;
}

float move_blend_for_speed(Ped ped, float speed)
{
    const float target = (speed > 0.05f) ? speed : kWalkSpeed;
    const float mbr = vi_nat::ped_mbr_for_speed(ped, target);
    if (mbr == mbr && mbr > 0.05f && mbr <= 3.0f)
        return std::clamp(mbr, 1.0f, 2.65f);
    return std::clamp(target / kWalkSpeed, 1.0f, 2.60f);
}

void prime_walk(Ped ped, float target_speed)
{
    const float spd = (target_speed > 0.05f) ? target_speed : kWalkSpeed;
    if (spd <= kWalkSpeed) {
        g_walk_mbr = 1.0f;
        g_walk_rate_ov = std::clamp(spd / kWalkSpeed, 0.45f, 1.0f);
    } else {
        g_walk_mbr = move_blend_for_speed(ped, spd);
        g_walk_rate_ov = 1.0f;
    }
    g_walk_primed = true;
    vi_nat::set_ped_max_mbr(ped, g_walk_mbr);
    vi_nat::set_ped_move_rate(ped, g_walk_rate_ov);
}

void tick_walk(Ped ped, const vi_cat::EmoteDef& e, bool walking_now)
{
    const float spd = (e.move_speed > 0.05f) ? e.move_speed : kWalkSpeed;
    if (!g_walk_primed)
        prime_walk(ped, spd);
    vi_nat::set_ped_max_mbr(ped, g_walk_mbr);
    if (walking_now)
        vi_nat::set_ped_move_rate(ped, g_walk_rate_ov);
}

void release_rotation(bool clear_tasks)
{
    const Ped h = g_rot_task_ped;
    g_rot_task_ped = {};
    g_has_heading_lock = false;
    if (clear_tasks && h.valid() && vi_nat::entity_exists(h))
        vi_nat::clear_ped_tasks(h, false);
}

// Forward declaration (needs g_partners check)
bool has_group_active();

void hold_rotation(Ped ped, bool moving)
{
    const bool moving_free = !g_cfg.cancel_on_move && moving;
    if ((!g_cfg.lock_rotation && !has_group_active() && !g_group_waiting) || g_walking || moving_free) {
        if (g_rot_task_ped.valid())
            release_rotation(true);
        g_has_heading_lock = false;
        return;
    }
    if (g_rot_task_ped != ped) {
        vi_nat::task_stand_still(ped, -1);
        g_rot_task_ped = ped;
        g_heading_lock = vi_nat::entity_heading(ped);
        g_heading_ped = ped;
        g_has_heading_lock = true;
        return;
    }
    if (!g_has_heading_lock || g_heading_ped != ped) {
        g_heading_lock = vi_nat::entity_heading(ped);
        g_heading_ped = ped;
        g_has_heading_lock = true;
        return;
    }
    const float d = wrap_pi(vi_nat::entity_heading(ped) - g_heading_lock);
    if (std::fabs(d) > 0.0175f)
        vi_nat::set_entity_heading(ped, g_heading_lock);
}

void do_walk(Ped ped, bool on)
{
    if (!ped.valid() || g_current_idx < 0 || g_current_idx >= static_cast<int>(g_catalog.size())) {
        g_walking = false;
        return;
    }
    const auto& e = g_catalog[static_cast<size_t>(g_current_idx)];
    if (!e.walk) {
        g_walking = false;
        return;
    }
    if (on) {
        g_walking = true;
        if (g_rot_task_ped.valid())
            release_rotation(true);
        if (!g_walk_primed)
            prime_walk(ped, e.move_speed);
        const std::string mv_clip = e.pose + "_move";
        if (vi_pose::clip_exists(mv_clip)) {
            vi_pose::PlayOpts opts{};
            opts.is_player = true;
            opts.keep_phase = true;
            vi_pose::play(pose_h(ped), mv_clip, opts);
        }
    } else {
        g_walking = false;
        vi_nat::set_ped_move_rate(ped, 1.0f);
        vi_pose::PlayOpts opts{};
        opts.is_player = true;
        opts.from_loop = true;
        opts.keep_phase = true;
        vi_pose::play(pose_h(ped), e.pose, opts);
    }
}

// ---- Terrain ground probe & ped geometry helpers ------------------------------------------------

bool probe_ground_z(float x, float y, float hint_z, float& out_z)
{
    if (vi_nat::get_ground_z(x, y, hint_z + 0.8f, out_z)) return true;
    return vi_nat::get_ground_z(x, y, hint_z + 2.2f, out_z);
}

bool bone_at(Ped h, const char* name, Vector3& out)
{
    const int idx = vi_nat::ped_bone_index(h, vi_nat::joaat(name));
    if (idx < 0) return false;
    const Vector3 p = vi_nat::bone_world_pos(h, idx);
    if (p.x == 0.0f && p.y == 0.0f && p.z == 0.0f) return false;
    out = p;
    return true;
}

struct PedMetrics {
    float size = 1.0f;
    bool has_drop = false;
    float drop = 0.92f;
};

PedMetrics measure_ped_size(Ped h)
{
    PedMetrics m{};
    float legs = 0.0f;
    int n = 0;
    bool has_f = false;
    float min_fz = 1e9f;
    static const char* kThigh[2] = {"SKEL_L_Thigh", "SKEL_R_Thigh"};
    static const char* kCalf[2] = {"SKEL_L_Calf", "SKEL_R_Calf"};
    static const char* kFoot[2] = {"SKEL_L_Foot", "SKEL_R_Foot"};
    for (int s = 0; s < 2; ++s) {
        Vector3 th{}, ca{}, fo{};
        const bool ok_t = bone_at(h, kThigh[s], th);
        const bool ok_c = bone_at(h, kCalf[s], ca);
        const bool ok_f = bone_at(h, kFoot[s], fo);
        if (ok_t && ok_c && ok_f) {
            const float a = std::sqrt((th.x - ca.x) * (th.x - ca.x) + (th.y - ca.y) * (th.y - ca.y) + (th.z - ca.z) * (th.z - ca.z));
            const float b = std::sqrt((ca.x - fo.x) * (ca.x - fo.x) + (ca.y - fo.y) * (ca.y - fo.y) + (ca.z - fo.z) * (ca.z - fo.z));
            if (a + b > 0.35f && a + b < 1.5f) {
                legs += a + b;
                ++n;
            }
        }
        if (ok_f) {
            min_fz = has_f ? std::min(min_fz, fo.z) : fo.z;
            has_f = true;
        }
    }
    if (n > 0) m.size = std::clamp((legs / static_cast<float>(n)) / 0.86f, 0.70f, 1.30f);
    if (has_f) {
        const Vector3 c = vi_nat::entity_coords(h);
        m.drop = c.z - min_fz;
        m.has_drop = true;
    }
    return m;
}

float ped_capsule_h(Ped h, const PedMetrics& pm, float fallback_cap, float fallback_size)
{
    const Vector3 o = vi_nat::entity_coords(h);
    if (!vi_nat::is_entity_in_air(h) && !vi_nat::is_ped_in_vehicle(h, false)) {
        float gz = 0.0f;
        if (probe_ground_z(o.x, o.y, o.z, gz)) {
            const float ch = o.z - gz;
            if (ch >= 0.80f && ch <= 1.18f) return ch;
        }
    }
    if (pm.has_drop && pm.drop >= 0.72f && pm.drop <= 1.10f)
        return std::clamp(pm.drop + 0.08f, 0.85f, 1.15f);
    const float ref_sz = fallback_size > 0.6f ? fallback_size : 1.0f;
    return std::clamp(fallback_cap * (pm.size / ref_sz), 0.85f, 1.15f);
}

void ped_basis(Ped h, float fb_fx, float fb_fy, float& fx, float& fy, float& rx, float& ry)
{
    const Vector3 f = vi_nat::entity_forward(h);
    const float fl = std::sqrt(f.x * f.x + f.y * f.y);
    if (fl > 0.5f) {
        fx = f.x / fl;
        fy = f.y / fl;
    } else {
        fx = fb_fx;
        fy = fb_fy;
    }
    rx = fy;
    ry = -fx;
}

// ---- Office Chariot Experimental Prop Manager (player + up to 12 party guests, exact 1:1 yaw/ground) ----

static const char* const kOfficeChairModels[] = {
    "prop_am_chair_office_01a",
    "prop_am_chair_office_01b",
    "prop_am_chair_office_04a",
    "prop_am_chair_office_03a",
    "prop_am_chair_office_07a",
};

struct PropState {
    Ped owner{};
    bool is_player = false;
    bool spawning = false;
    bool ready = false;
    uint64_t gen = 0;
    std::string emote_id;
    std::string model_name;
    Object obj{};
    float oz = -1.01f;
    int l_thigh = -1;
    int r_thigh = -1;
    float last_dx = -99999.0f, last_dy = -99999.0f, last_yaw = -99999.0f;
};

std::unordered_map<EntityKey, PropState, EntityKeyHash> g_props;
std::unordered_map<std::string, float> g_prop_oz_cache;
uint64_t g_prop_gen = 1;

struct SpawnPropReq {
    EntityKey owner_key{};
    uint64_t gen = 0;
    float x = 0, y = 0, z = 0, heading = 0;
};

int prop_guest_count()
{
    int n = 0;
    for (const auto& kv : g_props) {
        if (!kv.second.is_player) ++n;
    }
    return n;
}

void prop_live_pose(Ped ped, PropState& st, float& out_dx, float& out_dy, float& out_rel_yaw)
{
    out_dx = 0.0f;
    out_dy = 0.0f;
    out_rel_yaw = -180.0f; // idle_yaw: rz(180) + (-180) = 0 deg
    if (st.l_thigh < 0) st.l_thigh = vi_nat::ped_bone_index(ped, vi_nat::joaat("SKEL_L_Thigh"));
    if (st.r_thigh < 0) st.r_thigh = vi_nat::ped_bone_index(ped, vi_nat::joaat("SKEL_R_Thigh"));
    if (st.l_thigh < 0 || st.r_thigh < 0) return;

    const Vector3 lw = vi_nat::bone_world_pos(ped, st.l_thigh);
    const Vector3 rw = vi_nat::bone_world_pos(ped, st.r_thigh);
    if ((lw.x == 0.0f && lw.y == 0.0f && lw.z == 0.0f) || (rw.x == 0.0f && rw.y == 0.0f && rw.z == 0.0f)) return;
    const Vector3 lo = vi_nat::offset_from_world(ped, lw);
    const Vector3 ro = vi_nat::offset_from_world(ped, rw);
    const float vx = ro.x - lo.x;
    const float vy = ro.y - lo.y;
    if (vx * vx + vy * vy < 0.0025f) return;
    const float mz = 0.5f * (lo.z + ro.z);
    if (mz > -0.22f) return; // still standing / jumping in -> hold calm idle_yaw

    out_dx = std::clamp(0.5f * (lo.x + ro.x), -0.28f, 0.28f);
    out_dy = std::clamp(0.5f * (lo.y + ro.y), -0.28f, 0.28f);
    out_rel_yaw = std::atan2(vy, vx) * kRad2Deg;
}

void prop_attach_now(Ped ped, PropState& st, float dx, float dy, float yaw_deg)
{
    if (!st.obj.valid()) return;
    vi_nat::attach_entity(st.obj, ped, -1, {dx, dy, st.oz, 0.0f}, {0.0f, 0.0f, yaw_deg * kDeg2Rad, 0.0f});
    st.last_dx = dx;
    st.last_dy = dy;
    st.last_yaw = yaw_deg;
}

void KEROSENE_CALL spawn_chair_job(void* user)
{
    auto* req = static_cast<SpawnPropReq*>(user);
    const SpawnPropReq copy = *req;
    delete req;
    if (!g_api || !KEROSENE_API_HAS(g_api, spawn_object)) return;

    auto it = g_props.find(copy.owner_key);
    if (it == g_props.end() || it->second.gen != copy.gen) return;

    uint64_t out_h[2]{0, 0};
    const char* chosen = "";
    for (const char* name : kOfficeChairModels) {
        const uint64_t key = g_api->model_key(g_api->context, name);
        if (!key) continue;
        if (g_api->spawn_object(g_api->context, key, copy.x, copy.y, copy.z, copy.heading, out_h) == KEROSENE_OK &&
            (out_h[0] || out_h[1])) {
            chosen = name;
            break;
        }
    }
    it = g_props.find(copy.owner_key);
    if (!out_h[0] && !out_h[1]) {
        if (it != g_props.end() && it->second.gen == copy.gen) it->second.spawning = false;
        klog(KEROSENE_LOG_WARNING, "vi-emotes: could not spawn Office Chariot chair prop");
        return;
    }
    if (it == g_props.end() || it->second.gen != copy.gen) {
        if (KEROSENE_API_HAS(g_api, delete_spawned))
            g_api->delete_spawned(g_api->context, out_h);
        return;
    }

    PropState& st = it->second;
    st.obj = {out_h[0], out_h[1]};
    st.model_name = chosen;
    st.spawning = false;
    st.ready = true;
    vi_nat::set_entity_collision(st.obj, false, false, false);

    // Exact ground_align cache (matches vi_emotes.luau lines 1215-1237)
    float oz = -1.01f;
    if (vi_nat::entity_exists(st.owner)) {
        const uint64_t pmod = vi_nat::entity_model(st.owner);
        char ckey[96];
        std::snprintf(ckey, sizeof(ckey), "%llX|%s", static_cast<unsigned long long>(pmod), chosen);
        auto cit = g_prop_oz_cache.find(ckey);
        if (cit != g_prop_oz_cache.end()) {
            oz = cit->second;
        } else {
            const Vector3 pc = vi_nat::entity_coords(st.owner);
            vi_nat::set_entity_coords_no_offset(st.obj, {pc.x, pc.y, pc.z + 0.10f, 0.0f});
            if (vi_nat::place_object_on_ground(st.obj)) {
                const Vector3 oc = vi_nat::entity_coords(st.obj);
                const float dz = oc.z - pc.z;
                if (dz >= -1.08f && dz <= -0.92f) {
                    oz = dz;
                    g_prop_oz_cache[ckey] = dz;
                }
            }
        }
    }
    st.oz = oz;
    float dx = 0.0f, dy = 0.0f, rel_yaw = -180.0f;
    prop_live_pose(st.owner, st, dx, dy, rel_yaw);
    prop_attach_now(st.owner, st, dx, dy, 180.0f + rel_yaw);
}

void prop_stop_one(Ped ped)
{
    auto it = g_props.find(key_of(ped));
    if (it == g_props.end()) return;
    const Object obj = it->second.obj;
    g_props.erase(it);
    if (obj.valid()) {
        if (vi_nat::entity_exists(obj))
            vi_nat::detach_entity(obj, false, false);
        if (g_api && KEROSENE_API_HAS(g_api, delete_spawned)) {
            const uint64_t h[2]{obj.a, obj.b};
            g_api->delete_spawned(g_api->context, h);
        }
    }
}

void prop_stop_all()
{
    std::vector<Ped> peds;
    peds.reserve(g_props.size());
    for (const auto& kv : g_props) peds.push_back(kv.second.owner);
    for (Ped p : peds) prop_stop_one(p);
    g_props.clear();
}

void prop_start(Ped ped, const vi_cat::EmoteDef& e, bool is_player)
{
    if (e.id != "officechariot") {
        prop_stop_one(ped);
        return;
    }
    const EntityKey k = key_of(ped);
    auto it = g_props.find(k);
    if (it != g_props.end() && it->second.emote_id == e.id) {
        it->second.last_yaw = -99999.0f;
        return;
    }
    prop_stop_one(ped);
    if (!is_player && prop_guest_count() >= 12) return;
    if (!g_api || !KEROSENE_API_HAS(g_api, spawn_object)) return;

    PropState st{};
    st.owner = ped;
    st.is_player = is_player;
    st.spawning = true;
    st.ready = false;
    st.gen = ++g_prop_gen;
    st.emote_id = e.id;
    st.l_thigh = vi_nat::ped_bone_index(ped, vi_nat::joaat("SKEL_L_Thigh"));
    st.r_thigh = vi_nat::ped_bone_index(ped, vi_nat::joaat("SKEL_R_Thigh"));
    g_props[k] = st;

    const Vector3 pc = vi_nat::entity_coords(ped);
    auto* req = new SpawnPropReq{k, st.gen, pc.x, pc.y, pc.z + 0.25f, vi_nat::entity_heading(ped)};
    if (g_api->post_job(g_api->context, "VI Emotes chair prop", &spawn_chair_job, req) != KEROSENE_OK) {
        delete req;
        g_props.erase(k);
    }
}

void prop_tick()
{
    if (g_props.empty()) return;
    const bool paused = vi_pose::is_paused();
    std::vector<Ped> dead;
    for (auto& kv : g_props) {
        PropState& st = kv.second;
        if (!vi_nat::entity_exists(st.owner)) {
            dead.push_back(st.owner);
            continue;
        }
        if (!st.ready) continue;
        if (!st.obj.valid() || !vi_nat::entity_exists(st.obj)) {
            dead.push_back(st.owner);
            continue;
        }
        if (!paused) {
            float dx = 0.0f, dy = 0.0f, rel_yaw = -180.0f;
            prop_live_pose(st.owner, st, dx, dy, rel_yaw);
            const float yaw = 180.0f + rel_yaw;
            if (std::fabs(yaw - st.last_yaw) > 0.05f ||
                std::fabs(dx - st.last_dx) > 0.002f ||
                std::fabs(dy - st.last_dy) > 0.002f) {
                prop_attach_now(st.owner, st, dx, dy, yaw);
            }
        }
    }
    for (Ped p : dead) prop_stop_one(p);
}

// ---- Guest State Lock / Health / AI Enforcement (1:1 vi_emotes.luau) ----------------------------

struct GuestState {
    Ped h{};
    int hp = 100;
    bool has_hp = false;
    bool posed = true;
    bool frozen = false;
    double freeze_at = 0.0;
    float d2 = 0.0f;
};

std::unordered_map<EntityKey, GuestState, EntityKeyHash> g_guests;
std::vector<EntityKey> g_guest_keys;
std::unordered_map<EntityKey, double, EntityKeyHash> g_injured_until;
size_t g_guest_cursor = 0;

// Per-frame time-budgeted queues so 250-500 Party Mode NPCs NEVER stall a tick (>2ms)
std::vector<EntityKey> g_switch_queue;
int g_switch_target_idx = -1;
std::vector<Ped> g_release_queue;
std::vector<Ped> g_recruit_queue;

void lock_guest_state(Ped h, bool on, bool posed = true)
{
    if (!vi_nat::entity_exists(h)) return;
    vi_nat::set_blocking_non_temp(h, on);
    vi_nat::set_ped_keep_task(h, on);
    vi_nat::set_ped_ragdoll_from_player(h, !on);
    if (on) {
        vi_nat::set_ped_alertness(h, 0);
        if (posed) vi_nat::set_ped_ambient_anims(h, false);
    } else {
        vi_nat::set_ped_ambient_anims(h, true);
    }
}

bool guest_hurt_or_dead(Ped h, int saved_hp, bool has_hp)
{
    if (vi_nat::is_entity_dead(h) || vi_nat::is_ped_ragdoll(h) || vi_nat::damaged_by_veh(h))
        return true;
    if (has_hp && vi_nat::entity_health(h) < saved_hp - 1)
        return true;
    return false;
}

bool guest_broke_state(Ped h, bool posed)
{
    if (vi_nat::is_entity_attached_obj(h) ||
        vi_nat::is_ped_fleeing(h) ||
        vi_nat::is_ped_melee(h) ||
        vi_nat::is_ped_shooting(h) ||
        vi_nat::is_ped_running_phone_task(h) ||
        vi_nat::is_ped_running_item_task(h) ||
        vi_nat::is_ped_walking(h) ||
        vi_nat::is_ped_running(h) ||
        vi_nat::is_ped_sprinting(h))
        return true;
    if (posed && is_in_scenario(h))
        return true;
    return false;
}

void enforce_guest_lock(Ped h, bool posed, bool frozen)
{
    if (vi_nat::is_entity_attached_obj(h))
        vi_nat::detach_entity(h, true, true);
    if (posed && is_in_scenario(h))
        vi_nat::set_immediate_scenario_exit(h);
    lock_guest_state(h, true, posed);
    vi_nat::clear_secondary_task(h);
    vi_nat::clear_ped_tasks(h, true);
    level_upright(h);
    vi_nat::set_entity_velocity(h, {0.0f, 0.0f, 0.0f, 0.0f});
    if (frozen)
        vi_nat::freeze_entity(h, true);
    if (posed) {
        vi_nat::task_stand_still(h, -1);
        vi_nat::set_ik_enabled(h, false);
    }
}

// ---- Group Emotes: Terrain Grounding + JL_FIXED + Multi-Keyframe Reach-Aware 3D Arm IK ----------

struct GroupFrame {
    float px = 0, py = 0, pz = 0;
    float hd = 0, fx = 0, fy = 1, rx = 1, ry = 0;
    float ys = 1.0f;
    float size = 1.0f;
    float ground_z = 0.0f;
    float capsule_h = 1.0f;
};

struct IkKey {
    float t = 0;
    float lax = 0, lay = 0, laz = 0;
    float pbx = 0, pby = 0, pbz = 0;
};

struct TouchCurve {
    bool active = false;
    std::vector<IkKey> keys;
};

struct PartnerState {
    Ped h{};
    int role_idx = 0;
    bool frozen = false;
    double freeze_at = 0.0;
    int hp = 100;
    bool has_hp = false;
    float tx = 0, ty = 0, tz = 0;
    float tx_base = 0, ty_base = 0;
    float capsule_h = 1.0f;
    float heading = 0.0f;
    float fx = 0, fy = 1;
    float psize = 1.0f;
    float k = 1.0f;
    bool jl_locked = false;
    std::string jl_dir;
    std::string fix_key;
    int skel_a = 0, skel_b = 0;
    bool probe_done = false;
    int probe_tries = 0;
    int fixes = 0;
    const std::vector<vi_cat::TouchDef>* touch = nullptr;
    std::vector<vi_pose::ProbeResult> probes;
    std::vector<TouchCurve> ik;
};

bool g_has_group_fr = false;
GroupFrame g_group_fr{};
std::vector<PartnerState> g_partners;

bool has_group_active() { return g_has_group_fr && !g_partners.empty(); }

std::string jl_dir_from_size(float sa, float sb)
{
    if (sa >= 1.01f && sa <= 1.07f && sb >= 0.88f && sb <= 0.94f) return "J2L";
    if (sb >= 1.01f && sb <= 1.07f && sa >= 0.88f && sa <= 0.94f) return "L2J";
    return {};
}

std::string jl_dir_from_skel(int sa, int sb)
{
    // Jason = 867; Lucia = 928 or 902 depending on outfit
    if (sa == 867 && (sb == 928 || sb == 902)) return "J2L";
    if ((sa == 928 || sa == 902) && sb == 867) return "L2J";
    return {};
}

void partner_ground_z(PartnerState& p, const GroupFrame& fr)
{
    float gz = 0.0f;
    if (probe_ground_z(p.tx, p.ty, fr.pz, gz) && std::fabs(gz - fr.ground_z) <= 0.85f) {
        p.tz = gz + p.capsule_h;
    } else {
        p.tz = std::clamp(fr.ground_z + p.capsule_h, fr.pz - 0.35f, fr.pz + 0.35f);
    }
}

bool partner_place(PartnerState& p)
{
    vi_nat::freeze_entity(p.h, false);
    vi_nat::set_entity_coords_no_offset(p.h, {p.tx, p.ty, p.tz, 0.0f});
    Vector3 g = vi_nat::entity_coords(p.h);
    if ((g.x - p.tx) * (g.x - p.tx) + (g.y - p.ty) * (g.y - p.ty) > 0.04f) {
        vi_nat::set_entity_coords(p.h, {p.tx, p.ty, p.tz, 0.0f});
        g = vi_nat::entity_coords(p.h);
    }
    level_upright(p.h);
    vi_nat::set_entity_heading(p.h, p.heading);
    vi_nat::set_entity_velocity(p.h, {0.0f, 0.0f, 0.0f, 0.0f});
    if (p.frozen) vi_nat::freeze_entity(p.h, true);
    return (g.x - p.tx) * (g.x - p.tx) + (g.y - p.ty) * (g.y - p.ty) <= 0.04f;
}

void partner_free(Ped h)
{
    vi_pose::clear_hand_ik(pose_h(h));
    vi_pose::stop(pose_h(h));
    if (vi_nat::entity_exists(h)) {
        vi_nat::freeze_entity(h, false);
        vi_nat::set_ik_enabled(h, true);
        if (!vi_nat::is_entity_dead(h) && !vi_nat::is_ped_ragdoll(h) && !vi_nat::is_ped_in_vehicle(h, false))
            vi_nat::clear_ped_tasks(h, false);
        lock_guest_state(h, false, true);
    }
}

void group_release()
{
    const Ped player = vi_nat::player_ped();
    if (player.valid()) vi_pose::clear_hand_ik(pose_h(player));
    for (auto& p : g_partners) partner_free(p.h);
    g_partners.clear();
    g_has_group_fr = false;
    g_group_waiting = false;
    g_group_player_clip.clear();
    g_group_jl_dir.clear();
}

void clamp_to_reach(float x, float y, float z, float rmin, float rmax, float& ox, float& oy, float& oz)
{
    if (rmax <= 0.01f) { ox = x; oy = y; oz = z; return; }
    const float d = std::sqrt(x * x + y * y + z * z);
    if (d < 1e-5f) { ox = x; oy = y; oz = z; return; }
    if (d > rmax) { const float s = rmax / d; ox = x * s; oy = y * s; oz = z * s; }
    else if (rmin > 0.0f && d < rmin) { const float s = rmin / d; ox = x * s; oy = y * s; oz = z * s; }
    else { ox = x; oy = y; oz = z; }
}

void split_reach(float dx, float dy, float dz,
                 float awx, float awy, float awz, float armin, float armax,
                 float bwx, float bwy, float bwz, float brmin, float brmax,
                 float& lax, float& lay, float& laz,
                 float& pbx, float& pby, float& pbz,
                 float& out_unreach)
{
    float ax = 0, ay = 0, az = 0, bx = 0, by = 0, bz = 0;
    clamp_to_reach(awx - 0.5f * dx, awy - 0.5f * dy, awz - 0.5f * dz, armin, armax, ax, ay, az);
    clamp_to_reach(bwx + 0.5f * dx, bwy + 0.5f * dy, bwz + 0.5f * dz, brmin, brmax, bx, by, bz);
    lax = ax - awx; lay = ay - awy; laz = az - awz;
    pbx = bx - bwx; pby = by - bwy; pbz = bz - bwz;
    const float rx = dx - (pbx - lax);
    const float ry = dy - (pby - lay);
    const float rz = dz - (pbz - laz);
    if (rx * rx + ry * ry + rz * rz > 1e-6f) {
        float ax2 = 0, ay2 = 0, az2 = 0;
        clamp_to_reach(awx + lax - rx, awy + lay - ry, awz + laz - rz, armin, armax, ax2, ay2, az2);
        lax = ax2 - awx; lay = ay2 - awy; laz = az2 - awz;
        const float rx2 = dx - (pbx - lax);
        const float ry2 = dy - (pby - lay);
        const float rz2 = dz - (pbz - laz);
        float bx2 = 0, by2 = 0, bz2 = 0;
        clamp_to_reach(bwx + pbx + rx2, bwy + pby + ry2, bwz + pbz + rz2, brmin, brmax, bx2, by2, bz2);
        pbx = bx2 - bwx; pby = by2 - bwy; pbz = bz2 - bwz;
    }
    const float ex = dx - (pbx - lax);
    const float ey = dy - (pby - lay);
    const float ez = dz - (pbz - laz);
    out_unreach = std::sqrt(ex * ex + ey * ey + ez * ez);
}

void touch_gap_at(const std::vector<vi_cat::GapPoint>& gap, float t, float& out_f, float& out_r)
{
    out_f = 0.0f; out_r = 0.0f;
    if (gap.empty()) return;
    if (gap.size() == 1 || t <= gap.front().t) { out_f = gap.front().fwd; out_r = gap.front().right; return; }
    if (t >= gap.back().t) { out_f = gap.back().fwd; out_r = gap.back().right; return; }
    for (size_t i = 1; i < gap.size(); ++i) {
        if (t <= gap[i].t) {
            const auto& a = gap[i - 1];
            const auto& b = gap[i];
            const float u = (t - a.t) / std::max(b.t - a.t, 1e-4f);
            out_f = a.fwd + (b.fwd - a.fwd) * u;
            out_r = a.right + (b.right - a.right) * u;
            return;
        }
    }
}

int bone_side(const char* name)
{
    if (!name) return -1;
    if (std::strstr(name, "_L_")) return 0;
    if (std::strstr(name, "_R_")) return 1;
    return -1;
}

float probe_recompute_ik(Ped ped, PartnerState& p, const GroupFrame& fr, bool just_placed)
{
    if (!p.touch) return 0.0f;
    const Vector3 lp = vi_nat::entity_coords(ped);
    const Vector3 hp = just_placed ? Vector3{p.tx, p.ty, p.tz, 0.0f} : vi_nat::entity_coords(p.h);
    float lfx, lfy, lrx, lry, pfx, pfy, prx, pry;
    ped_basis(ped, fr.fx, fr.fy, lfx, lfy, lrx, lry);
    ped_basis(p.h, p.fx, p.fy, pfx, pfy, prx, pry);

    p.ik.resize(p.touch->size());
    float max_unreach = 0.0f;
    for (size_t ti = 0; ti < p.touch->size(); ++ti) {
        const auto& tc = (*p.touch)[ti];
        if (ti >= p.probes.size() || !p.probes[ti].ready || p.probes[ti].pts.empty()) continue;
        const auto& pr = p.probes[ti];
        const float g_scale = tc.exact_gap ? 1.0f : p.k;

        struct RawD { float dx, dy, dz; };
        std::vector<RawD> raw(pr.pts.size());
        float sdx = 0, sdy = 0, sdz = 0;
        for (size_t k = 0; k < pr.pts.size(); ++k) {
            const auto& pt = pr.pts[k];
            float dx = 0, dy = 0, dz = 0;
            if (tc.height_only) {
                dz = std::clamp((lp.z + pt.az) - (hp.z + pt.bz), -0.60f, 0.60f);
            } else {
                const float la_wx = lrx * pt.ax + lfx * pt.ay;
                const float la_wy = lry * pt.ax + lfy * pt.ay;
                const float pb_wx = prx * pt.bx + pfx * pt.by;
                const float pb_wy = pry * pt.bx + pfy * pt.by;
                float ef = 0, er = 0;
                touch_gap_at(tc.gap, pt.t, ef, er);
                const float gwx = (lfx * ef + lrx * er) * g_scale;
                const float gwy = (lfy * ef + lry * er) * g_scale;
                const float gwz = tc.ez * g_scale;
                dx = std::clamp((lp.x + la_wx) - (hp.x + pb_wx) - gwx, -0.45f, 0.45f);
                dy = std::clamp((lp.y + la_wy) - (hp.y + pb_wy) - gwy, -0.45f, 0.45f);
                dz = std::clamp((lp.z + pt.az) - (hp.z + pt.bz) - gwz, -0.60f, 0.60f);
            }
            raw[k] = {dx, dy, dz};
            sdx += dx; sdy += dy; sdz += dz;
        }
        const float inv_n = 1.0f / static_cast<float>(pr.pts.size());
        const float adx = sdx * inv_n, ady = sdy * inv_n, adz = sdz * inv_n;

        TouchCurve& st = p.ik[ti];
        st.keys.clear();
        st.keys.reserve(pr.pts.size());
        for (size_t k = 0; k < pr.pts.size(); ++k) {
            const auto& pt = pr.pts[k];
            const float dx = tc.avg_delta ? adx : raw[k].dx;
            const float dy = tc.avg_delta ? ady : raw[k].dy;
            const float dz = tc.avg_delta ? adz : raw[k].dz;
            const float awx = lrx * (pt.wax - pt.sax) + lfx * (pt.way - pt.say);
            const float awy = lry * (pt.wax - pt.sax) + lfy * (pt.way - pt.say);
            const float awz = pt.waz - pt.saz;
            const float bwx = prx * (pt.wbx - pt.sbx) + pfx * (pt.wby - pt.sby);
            const float bwy = pry * (pt.wbx - pt.sbx) + pfy * (pt.wby - pt.sby);
            const float bwz = pt.wbz - pt.sbz;

            IkKey key{};
            key.t = pt.t;
            float unreach = 0.0f;
            if (std::strcmp(tc.one_sided, "a") == 0) {
                float cax, cay, caz;
                clamp_to_reach(awx - dx, awy - dy, awz - dz, pr.rmin_a, pr.rmax_a, cax, cay, caz);
                key.lax = cax - awx; key.lay = cay - awy; key.laz = caz - awz;
                const float ex = key.lax + dx, ey = key.lay + dy, ez = key.laz + dz;
                unreach = std::sqrt(ex * ex + ey * ey + ez * ez);
            } else if (std::strcmp(tc.one_sided, "b") == 0) {
                float cbx, cby, cbz;
                clamp_to_reach(bwx + dx, bwy + dy, bwz + dz, pr.rmin_b, pr.rmax_b, cbx, cby, cbz);
                key.pbx = cbx - bwx; key.pby = cby - bwy; key.pbz = cbz - bwz;
                const float ex = key.pbx - dx, ey = key.pby - dy, ez = key.pbz - dz;
                unreach = std::sqrt(ex * ex + ey * ey + ez * ez);
            } else {
                split_reach(dx, dy, dz, awx, awy, awz, pr.rmin_a, pr.rmax_a, bwx, bwy, bwz, pr.rmin_b, pr.rmax_b,
                            key.lax, key.lay, key.laz, key.pbx, key.pby, key.pbz, unreach);
            }
            max_unreach = std::max(max_unreach, unreach);
            st.keys.push_back(key);
        }
    }
    return max_unreach;
}

void probe_partner(Ped ped, PartnerState& p, const GroupFrame& fr)
{
    if (p.probe_done || !p.touch || p.touch->empty()) return;
    if (++p.probe_tries > 45) { p.probe_done = true; return; }
    p.probes.resize(p.touch->size());
    bool all_ok = true;
    for (size_t ti = 0; ti < p.touch->size(); ++ti) {
        if (p.probes[ti].ready) continue;
        const auto& tc = (*p.touch)[ti];
        const float span = std::max(0.0f, tc.t1 - tc.t0);
        const int n_pts = (span <= 0.25f) ? 1 : std::clamp(static_cast<int>(std::ceil(span / 0.35f)) + 1, 2, 8);
        const float t0 = (n_pts == 1) ? tc.t_probe : tc.t0;
        const float t1 = (n_pts == 1) ? tc.t_probe : tc.t1;
        vi_pose::ProbeResult pr{};
        if (vi_pose::probe_contact(pose_h(ped), pose_h(p.h), tc.bone_a, tc.bone_b, t0, t1, n_pts, pr) && pr.ready) {
            p.skel_a = pr.skel_a;
            p.skel_b = pr.skel_b;
            p.probes[ti] = std::move(pr);
        } else {
            all_ok = false;
        }
    }
    if (!all_ok) return;
    p.probe_done = true;

    const Vector3 lp = vi_nat::entity_coords(ped);
    float lfx, lfy, lrx, lry, pfx, pfy, prx, pry;
    ped_basis(ped, fr.fx, fr.fy, lfx, lfy, lrx, lry);
    ped_basis(p.h, p.fx, p.fy, pfx, pfy, prx, pry);

    float sum_x = 0, sum_y = 0;
    int cnt_p = 0;
    bool has_primary = false;
    float primary_t = 0.0f;
    for (size_t ti = 0; ti < p.touch->size(); ++ti) {
        const auto& tc = (*p.touch)[ti];
        const auto& pr = p.probes[ti];
        if (!tc.height_only && tc.one_sided[0] == '\0' && pr.ready && !pr.pts.empty()) {
            const float t_mid = tc.t_probe;
            if (!has_primary) { primary_t = t_mid; has_primary = true; }
            if (std::fabs(t_mid - primary_t) <= 0.25f) {
                for (const auto& pt : pr.pts) {
                    const float la_wx = lrx * pt.ax + lfx * pt.ay;
                    const float la_wy = lry * pt.ax + lfy * pt.ay;
                    const float pb_wx = prx * pt.bx + pfx * pt.by;
                    const float pb_wy = pry * pt.bx + pfy * pt.by;
                    float ef = 0, er = 0;
                    touch_gap_at(tc.gap, pt.t, ef, er);
                    const float gwx = (lfx * ef + lrx * er) * p.k;
                    const float gwy = (lfy * ef + lry * er) * p.k;
                    sum_x += lp.x + la_wx - pb_wx - gwx;
                    sum_y += lp.y + la_wy - pb_wy - gwy;
                    ++cnt_p;
                }
            }
        }
    }

    bool did_place = false;
    const std::string jl = jl_dir_from_skel(p.skel_a, p.skel_b);
    p.jl_dir = jl;
    const auto& jl_map = vi_cat::jl_fixed_spots();
    auto jl_it = jl.empty() ? jl_map.end() : jl_map.find(p.fix_key + ":" + jl);
    if (jl_it != jl_map.end()) {
        const float wtx = lp.x + lrx * jl_it->second.x + lfx * jl_it->second.y;
        const float wty = lp.y + lry * jl_it->second.x + lfy * jl_it->second.y;
        if (std::fabs(wtx - p.tx) > 0.002f || std::fabs(wty - p.ty) > 0.002f) {
            p.tx = wtx; p.ty = wty; did_place = true;
        }
        p.jl_locked = true;
    } else if (p.jl_locked) {
        p.jl_locked = false;
    }

    if (!p.jl_locked && cnt_p > 0) {
        float wtx = sum_x / static_cast<float>(cnt_p);
        float wty = sum_y / static_cast<float>(cnt_p);
        const float sdx = wtx - p.tx_base, sdy = wty - p.ty_base;
        const float sm = std::sqrt(sdx * sdx + sdy * sdy);
        if (sm > 0.65f) { wtx = p.tx_base + sdx / sm * 0.65f; wty = p.ty_base + sdy / sm * 0.65f; }
        if (std::fabs(wtx - p.tx) > 0.002f || std::fabs(wty - p.ty) > 0.002f) {
            p.tx = wtx; p.ty = wty; did_place = true;
        }
    }

    if (did_place) partner_ground_z(p, fr);
    float max_unreach = probe_recompute_ik(ped, p, fr, did_place);
    if (!p.jl_locked && cnt_p > 0 && max_unreach > 0.002f) {
        float closed = 0.0f;
        for (int it = 0; it < 12 && max_unreach > 0.002f && closed < 0.18f; ++it) {
            const float rx_v = lp.x - p.tx, ry_v = lp.y - p.ty;
            const float rl = std::sqrt(rx_v * rx_v + ry_v * ry_v);
            if (rl < 0.20f) break;
            const float step = std::min({0.02f, max_unreach * 0.65f, 0.18f - closed});
            p.tx += (rx_v / rl) * step;
            p.ty += (ry_v / rl) * step;
            closed += step;
            did_place = true;
            partner_ground_z(p, fr);
            max_unreach = probe_recompute_ik(ped, p, fr, true);
        }
    }
    if (did_place) partner_place(p);
    klog(KEROSENE_LOG_INFO, "vi-emotes: group probe %s [%s %d/%d] err=%.1fmm",
         p.fix_key.c_str(), jl.empty() ? "DYN" : jl.c_str(), p.skel_a, p.skel_b, max_unreach * 1000.0f);
}

void eval_curve(const TouchCurve& st, float ct, float& lax, float& lay, float& laz, float& pbx, float& pby, float& pbz)
{
    if (st.keys.empty()) { lax = lay = laz = pbx = pby = pbz = 0.0f; return; }
    if (st.keys.size() == 1 || ct <= st.keys.front().t) {
        const auto& c = st.keys.front();
        lax = c.lax; lay = c.lay; laz = c.laz; pbx = c.pbx; pby = c.pby; pbz = c.pbz;
        return;
    }
    if (ct >= st.keys.back().t) {
        const auto& c = st.keys.back();
        lax = c.lax; lay = c.lay; laz = c.laz; pbx = c.pbx; pby = c.pby; pbz = c.pbz;
        return;
    }
    for (size_t i = 1; i < st.keys.size(); ++i) {
        if (ct <= st.keys[i].t) {
            const auto& a = st.keys[i - 1];
            const auto& b = st.keys[i];
            const float u = (ct - a.t) / std::max(b.t - a.t, 1e-4f);
            lax = a.lax + (b.lax - a.lax) * u; lay = a.lay + (b.lay - a.lay) * u; laz = a.laz + (b.laz - a.laz) * u;
            pbx = a.pbx + (b.pbx - a.pbx) * u; pby = a.pby + (b.pby - a.pby) * u; pbz = a.pbz + (b.pbz - a.pbz) * u;
            return;
        }
    }
}

void touch_tick(Ped ped)
{
    if (g_current_idx < 0 || !g_has_group_fr || g_partners.empty()) return;
    const auto& e = g_catalog[static_cast<size_t>(g_current_idx)];
    float ct = static_cast<float>(g_current_t);
    if (e.loops && e.loop_s > 0.0f && ct > e.intro_s)
        ct = e.intro_s + std::fmod(ct - e.intro_s, e.loop_s);

    float lfx, lfy, lrx, lry;
    ped_basis(ped, g_group_fr.fx, g_group_fr.fy, lfx, lfy, lrx, lry);
    struct Cmd { bool set = false; float dr = 0, df = 0, dz = 0, w = 0; };
    Cmd l_cmd[2]{};
    bool l_clr[2]{false, false};

    for (auto& p : g_partners) {
        if (!p.touch || p.touch->empty()) continue;
        if (!p.probe_done) probe_partner(ped, p, g_group_fr);
        float pfx, pfy, prx, pry;
        ped_basis(p.h, p.fx, p.fy, pfx, pfy, prx, pry);
        Cmd p_cmd[2]{};
        bool p_clr[2]{false, false};
        for (size_t ti = 0; ti < p.touch->size(); ++ti) {
            if (ti >= p.ik.size()) continue;
            const auto& tc = (*p.touch)[ti];
            auto& st = p.ik[ti];
            const int sa = bone_side(tc.bone_a);
            const int sb = bone_side(tc.bone_b);
            if (ct >= tc.t0 - tc.lead && ct <= tc.t1 + tc.tail) {
                float w = 1.0f;
                if (ct < tc.t0 && tc.lead > 1e-3f) {
                    const float u = std::clamp((ct - (tc.t0 - tc.lead)) / tc.lead, 0.0f, 1.0f);
                    w = u * u * (3.0f - 2.0f * u);
                } else if (ct > tc.t1 && tc.tail > 1e-3f) {
                    const float u = std::clamp(1.0f - (ct - tc.t1) / tc.tail, 0.0f, 1.0f);
                    w = u * u * (3.0f - 2.0f * u);
                }
                float lx, ly, lz, px, py, pz;
                eval_curve(st, ct, lx, ly, lz, px, py, pz);
                if (w > 1e-4f && (std::fabs(lx) + std::fabs(ly) + std::fabs(lz) + std::fabs(px) + std::fabs(py) + std::fabs(pz)) > 0.004f) {
                    if (sa >= 0 && (!l_cmd[sa].set || w > l_cmd[sa].w))
                        l_cmd[sa] = {true, lx * lrx + ly * lry, lx * lfx + ly * lfy, lz, w};
                    if (sb >= 0 && (!p_cmd[sb].set || w > p_cmd[sb].w))
                        p_cmd[sb] = {true, px * prx + py * pry, px * pfx + py * pfy, pz, w};
                    st.active = true;
                }
            } else if (st.active) {
                if (sa >= 0) l_clr[sa] = true;
                if (sb >= 0) p_clr[sb] = true;
                st.active = false;
            }
        }
        for (int s = 0; s < 2; ++s) {
            if (p_cmd[s].set) vi_pose::set_hand_ik(pose_h(p.h), s, p_cmd[s].dr, p_cmd[s].df, p_cmd[s].dz, p_cmd[s].w);
            else if (p_clr[s]) vi_pose::set_hand_ik(pose_h(p.h), s, 0, 0, 0, 0);
        }
    }
    for (int s = 0; s < 2; ++s) {
        if (l_cmd[s].set) vi_pose::set_hand_ik(pose_h(ped), s, l_cmd[s].dr, l_cmd[s].df, l_cmd[s].dz, l_cmd[s].w);
        else if (l_clr[s]) vi_pose::set_hand_ik(pose_h(ped), s, 0, 0, 0, 0);
    }
}

std::vector<Ped> find_group_candidates(Ped player)
{
    const Vector3 pc = vi_nat::entity_coords(player);
    std::vector<vi_pose::Handle16> raw;
    vi_pose::scan_peds(pose_h(player), pc.x, pc.y, pc.z, kGroupRadius + 1.5f, raw);
    std::vector<Ped> native_list;
    if (raw.empty()) vi_nat::get_nearby_peds_seh(player, native_list);

    struct Cand { Ped h; float d2; };
    std::vector<Cand> cands;
    std::unordered_set<EntityKey, EntityKeyHash> seen;
    auto consider = [&](Ped h) {
        if (!h.valid() || h == player || !seen.insert(key_of(h)).second) return;
        if (vi_nat::is_ped_player(h) || !vi_nat::is_ped_human(h)) return;
        if (!can_recruit_guest(h)) return;
        const Vector3 c = vi_nat::entity_coords(h);
        const float dx = c.x - pc.x, dy = c.y - pc.y, dz = c.z - pc.z;
        const float d2 = dx * dx + dy * dy;
        if (d2 <= kGroupRadius * kGroupRadius && std::fabs(dz) <= 1.5f)
            cands.push_back({h, d2});
    };
    for (auto rh : raw) consider(from_pose_h(rh));
    for (auto nh : native_list) consider(nh);
    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.d2 < b.d2; });
    std::vector<Ped> out;
    out.reserve(cands.size());
    for (const auto& c : cands) out.push_back(c.h);
    return out;
}

void partner_add(const vi_cat::EmoteDef& e, const GroupFrame& fr, size_t ri, Ped ph)
{
    const EntityKey pk = key_of(ph);
    if (g_guests.erase(pk) > 0) {
        g_guest_keys.erase(std::remove(g_guest_keys.begin(), g_guest_keys.end(), pk), g_guest_keys.end());
    }
    const auto& role = e.group[ri];
    const PedMetrics pm = measure_ped_size(ph);
    const float cap = ped_capsule_h(ph, pm, fr.capsule_h, fr.size);
    const float k = 0.5f * (fr.size + pm.size);
    const std::string fix_key = e.pose + ":" + std::to_string(ri + 1);
    const std::string jdir = jl_dir_from_size(fr.size, pm.size);
    const auto& jl_map = vi_cat::jl_fixed_spots();
    auto jit = jdir.empty() ? jl_map.end() : jl_map.find(fix_key + ":" + jdir);

    const float rx_off = (jit != jl_map.end()) ? jit->second.x : (role.x * k);
    const float ry_off = (jit != jl_map.end()) ? jit->second.y : (role.y * k);
    const float tx = fr.px + fr.rx * rx_off + fr.fx * ry_off;
    const float ty = fr.py + fr.ry * rx_off + fr.fy * ry_off;
    const float yang = fr.ys * role.yaw * kDeg2Rad;
    const float th = wrap_2pi(fr.hd + yang);
    const float yc = std::cos(yang), ys = std::sin(yang);

    lock_guest_state(ph, true, true);
    vi_nat::clear_last_damage(ph);
    if (vi_nat::is_entity_attached_obj(ph)) vi_nat::detach_entity(ph, true, true);
    if (is_in_scenario(ph)) vi_nat::set_immediate_scenario_exit(ph);
    vi_nat::clear_secondary_task(ph);
    vi_nat::clear_ped_tasks(ph, true);

    PartnerState ps{};
    ps.h = ph;
    ps.role_idx = static_cast<int>(ri);
    ps.freeze_at = g_clock + 0.45;
    ps.hp = vi_nat::entity_health(ph);
    ps.has_hp = true;
    ps.tx = tx; ps.ty = ty; ps.tz = fr.pz;
    ps.tx_base = tx; ps.ty_base = ty;
    ps.capsule_h = cap;
    ps.heading = th;
    ps.fx = fr.fx * yc - fr.fy * ys;
    ps.fy = fr.fx * ys + fr.fy * yc;
    ps.psize = pm.size;
    ps.k = k;
    ps.jl_locked = (jit != jl_map.end());
    ps.jl_dir = jdir;
    ps.fix_key = fix_key;
    ps.touch = &role.touch;
    if (jdir == "J2L" && !role.touch_j2l.empty()) ps.touch = &role.touch_j2l;
    else if (jdir == "L2J" && !role.touch_l2j.empty()) ps.touch = &role.touch_l2j;
    partner_ground_z(ps, fr);
    partner_place(ps);

    vi_nat::task_stand_still(ph, -1);
    vi_nat::set_ik_enabled(ph, false);
    std::string pclip = role.clip;
    if (ri == 0 && !jdir.empty() && e.has_jl_clips) {
        if (jdir == "J2L" && e.jl_j2l.partner[0]) pclip = e.jl_j2l.partner;
        else if (jdir == "L2J" && e.jl_l2j.partner[0]) pclip = e.jl_l2j.partner;
    }
    vi_pose::PlayOpts ppopts{};
    ppopts.sync = true;
    ppopts.is_player = false;
    ppopts.sync_clip = g_group_player_clip.empty() ? e.pose : g_group_player_clip;
    ppopts.fixed_facing = true;
    vi_pose::play(pose_h(ph), pclip, ppopts);
    g_partners.push_back(std::move(ps));
}

void group_fill_tick(Ped ped)
{
    if (g_current_idx < 0 || !g_has_group_fr || g_clock < g_group_fill_at) return;
    const auto& e = g_catalog[static_cast<size_t>(g_current_idx)];
    if (e.group.empty() || !e.loops || g_partners.size() >= e.group.size()) return;
    g_group_fill_at = g_clock + 0.6;

    std::vector<bool> used(e.group.size(), false);
    std::unordered_set<EntityKey, EntityKeyHash> active;
    for (const auto& p : g_partners) {
        if (p.role_idx >= 0 && p.role_idx < static_cast<int>(used.size()))
            used[static_cast<size_t>(p.role_idx)] = true;
        active.insert(key_of(p.h));
    }
    const auto cands = find_group_candidates(ped);
    for (Ped ch : cands) {
        if (active.count(key_of(ch))) continue;
        int free_role = -1;
        for (size_t i = 0; i < used.size(); ++i) {
            if (!used[i]) { free_role = static_cast<int>(i); break; }
        }
        if (free_role < 0) break;
        used[static_cast<size_t>(free_role)] = true;
        active.insert(key_of(ch));
        partner_add(e, g_group_fr, static_cast<size_t>(free_role), ch);
    }
}

void group_watch_tick(Ped ped)
{
    if (g_partners.empty()) return;
    const Vector3 pc = vi_nat::entity_coords(ped);
    for (size_t i = g_partners.size(); i-- > 0;) {
        auto& p = g_partners[i];
        bool keep = vi_nat::entity_exists(p.h) &&
                    !guest_hurt_or_dead(p.h, p.hp, p.has_hp) &&
                    !vi_nat::is_ped_in_vehicle(p.h, false) &&
                    !vi_nat::is_ped_swimming(p.h);
        if (keep) {
            const Vector3 hc = vi_nat::entity_coords(p.h);
            const float dx = hc.x - pc.x, dy = hc.y - pc.y, dz = hc.z - pc.z;
            if (dx * dx + dy * dy + dz * dz > 36.0f) keep = false;
        }
        if (!keep) {
            partner_free(p.h);
            g_partners.erase(g_partners.begin() + static_cast<ptrdiff_t>(i));
            continue;
        }
        if (!p.frozen && g_clock >= p.freeze_at &&
            (!vi_nat::is_entity_in_air(p.h) || g_clock >= p.freeze_at + 1.2)) {
            const Vector3 settled = vi_nat::entity_coords(p.h);
            if (std::fabs(settled.z - p.tz) <= 0.55f) p.tz = settled.z;
            level_upright(p.h);
            vi_nat::set_entity_heading(p.h, p.heading);
            vi_nat::set_entity_velocity(p.h, {0.0f, 0.0f, 0.0f, 0.0f});
            vi_nat::freeze_entity(p.h, true);
            p.frozen = true;
            if (p.probe_done) probe_recompute_ik(ped, p, g_group_fr, false);
        }
        const Vector3 hc = vi_nat::entity_coords(p.h);
        const float dist = std::sqrt((hc.x - p.tx) * (hc.x - p.tx) + (hc.y - p.ty) * (hc.y - p.ty));
        const float dh = std::fabs(wrap_pi(vi_nat::entity_heading(p.h) - p.heading));
        if (dist > 0.25f || dh * kRad2Deg > 8.0f) {
            ++p.fixes;
            partner_place(p);
        }
        if (guest_broke_state(p.h, true)) {
            enforce_guest_lock(p.h, true, p.frozen);
        } else {
            vi_nat::set_ik_enabled(p.h, false);
        }
    }
}

// ---- Party Mode / NPC Sync (1:1 vi_emotes.luau) -------------------------------------------------

void guest_release_one(Ped h)
{
    prop_stop_one(h);
    vi_pose::stop(pose_h(h));
    if (vi_nat::entity_exists(h)) {
        vi_nat::freeze_entity(h, false);
        vi_nat::set_ik_enabled(h, true);
        if (!vi_nat::is_entity_dead(h) && !vi_nat::is_ped_ragdoll(h) && !vi_nat::is_ped_in_vehicle(h, false))
            vi_nat::clear_ped_tasks(h, false);
        lock_guest_state(h, false, true);
    }
}

void drain_release_queue(size_t budget)
{
    size_t done = 0;
    while (!g_release_queue.empty() && done < budget) {
        const Ped h = g_release_queue.back();
        g_release_queue.pop_back();
        // Skip if re-recruited into active guests or partners
        if (g_guests.count(key_of(h))) continue;
        guest_release_one(h);
        ++done;
    }
}

void end_sync()
{
    g_switch_queue.clear();
    g_switch_target_idx = -1;
    g_recruit_queue.clear();
    // Stop every guest's pose slot IMMEDIATELY (<0.05ms pure C++) so they stop dancing on frame 0,
    // then drain native unfreeze/task-clear over a few frames (zero 180ms hitch on 270+ NPCs!)
    for (auto& kv : g_guests) {
        vi_pose::stop(pose_h(kv.second.h));
        g_release_queue.push_back(kv.second.h);
    }
    g_guests.clear();
    g_guest_keys.clear();
    g_injured_until.clear();
    g_guest_cursor = 0;
    g_sync_emote_idx = -1;
    g_cfg.party_mode = false;
    drain_release_queue(16);
}

void start_on_guest(Ped h, const vi_cat::EmoteDef& e)
{
    vi_nat::task_stand_still(h, -1);
    vi_nat::set_ik_enabled(h, false);
    vi_pose::PlayOpts opts{};
    opts.sync = true;
    opts.is_player = false;
    opts.sync_clip = e.pose;
    vi_pose::play(pose_h(h), e.pose, opts);
    prop_start(h, e, false);
}

void switch_guests(int emote_idx)
{
    if (emote_idx < 0 || emote_idx >= static_cast<int>(g_catalog.size())) return;
    g_sync_emote_idx = emote_idx;
    g_switch_target_idx = emote_idx;
    g_switch_queue = g_guest_keys;
    // Closest first so nearby NPCs switch on frame 0 (back of vector is popped first)
    std::sort(g_switch_queue.begin(), g_switch_queue.end(), [](const EntityKey& a, const EntityKey& b) {
        auto ia = g_guests.find(a);
        auto ib = g_guests.find(b);
        const float da = (ia != g_guests.end()) ? ia->second.d2 : 1e9f;
        const float db = (ib != g_guests.end()) ? ib->second.d2 : 1e9f;
        return da > db;
    });
}

void drain_switch_queue(size_t budget)
{
    if (g_switch_queue.empty() || g_switch_target_idx < 0 || g_switch_target_idx >= static_cast<int>(g_catalog.size())) {
        g_switch_queue.clear();
        return;
    }
    if (g_switch_target_idx != g_sync_emote_idx) {
        g_switch_queue.clear();
        return;
    }
    const auto& e = g_catalog[static_cast<size_t>(g_switch_target_idx)];
    size_t done = 0;
    while (!g_switch_queue.empty() && done < budget) {
        const EntityKey k = g_switch_queue.back();
        g_switch_queue.pop_back();
        auto it = g_guests.find(k);
        if (it == g_guests.end()) continue;
        GuestState& gs = it->second;
        if (!vi_nat::entity_exists(gs.h)) continue;
        vi_nat::clear_ped_tasks(gs.h, true);
        start_on_guest(gs.h, e);
        lock_guest_state(gs.h, true, true);
        gs.posed = true;
        ++done;
    }
}

void party_watch_tick(Ped player)
{
    if (g_guest_keys.empty() || g_sync_emote_idx < 0) return;
    const Vector3 pc = vi_nat::entity_coords(player);
    const float max_r = static_cast<float>(g_cfg.party_radius);
    const float drop_r2 = (max_r + 25.0f) * (max_r + 25.0f);

    const size_t n = g_guest_keys.size();
    const size_t checks = std::min<size_t>(n, 12); // <1ms per tick even with 500 NPCs
    for (size_t c = 0; c < checks && !g_guest_keys.empty(); ++c) {
        if (g_guest_cursor >= g_guest_keys.size()) g_guest_cursor = 0;
        const EntityKey k = g_guest_keys[g_guest_cursor];
        auto it = g_guests.find(k);
        if (it == g_guests.end()) {
            g_guest_keys.erase(g_guest_keys.begin() + static_cast<ptrdiff_t>(g_guest_cursor));
            continue;
        }
        auto& gs = it->second;
        const bool exists_ok = vi_nat::entity_exists(gs.h);
        const bool hurt = exists_ok && guest_hurt_or_dead(gs.h, gs.hp, gs.has_hp);
        bool keep = exists_ok && !hurt && !vi_nat::is_ped_in_vehicle(gs.h, false) &&
                    !is_attached_blocking(gs.h) && !vi_nat::is_ped_swimming(gs.h);
        if (keep) {
            const Vector3 gc = vi_nat::entity_coords(gs.h);
            const float dx = gc.x - pc.x, dy = gc.y - pc.y, dz = gc.z - pc.z;
            gs.d2 = dx * dx + dy * dy + dz * dz;
            if (g_current_idx >= 0 && gs.d2 > drop_r2) keep = false;
        }
        if (!keep) {
            guest_release_one(gs.h);
            if (hurt) g_injured_until[k] = g_clock + 8.0;
            g_guests.erase(it);
            g_guest_keys.erase(g_guest_keys.begin() + static_cast<ptrdiff_t>(g_guest_cursor));
            continue;
        }
        if (!gs.frozen && g_clock >= gs.freeze_at &&
            (!vi_nat::is_entity_in_air(gs.h) || g_clock >= gs.freeze_at + 1.2)) {
            level_upright(gs.h);
            vi_nat::set_entity_velocity(gs.h, {0.0f, 0.0f, 0.0f, 0.0f});
            vi_nat::freeze_entity(gs.h, true);
            gs.frozen = true;
        }
        if (gs.d2 <= 65.0f * 65.0f) {
            if (guest_broke_state(gs.h, gs.posed)) {
                enforce_guest_lock(gs.h, gs.posed, gs.frozen);
            } else if (gs.posed) {
                vi_nat::set_ik_enabled(gs.h, false);
            }
        }
        ++g_guest_cursor;
    }
}

void drain_recruit_queue(Ped player, size_t budget)
{
    if (g_recruit_queue.empty() || g_sync_emote_idx < 0 || g_sync_emote_idx >= static_cast<int>(g_catalog.size())) {
        g_recruit_queue.clear();
        return;
    }
    const auto& e = g_catalog[static_cast<size_t>(g_sync_emote_idx)];
    if (!e.party || !e.group.empty()) {
        g_recruit_queue.clear();
        return;
    }
    const Vector3 pc = vi_nat::entity_coords(player);
    const float r2 = static_cast<float>(g_cfg.party_radius) * static_cast<float>(g_cfg.party_radius);
    size_t added = 0;
    size_t checked = 0;
    while (!g_recruit_queue.empty() && added < budget && checked < budget * 3) {
        if (static_cast<int>(g_guests.size()) >= g_cfg.party_max) {
            g_recruit_queue.clear();
            break;
        }
        const Ped h = g_recruit_queue.back();
        g_recruit_queue.pop_back();
        ++checked;
        const EntityKey k = key_of(h);
        if (!h.valid() || h == player || g_guests.count(k) || g_injured_until.count(k)) continue;
        if (!vi_nat::entity_exists(h)) continue;
        if (vi_nat::is_ped_player(h) || !vi_nat::is_ped_human(h) || !can_recruit_guest(h)) continue;
        const Vector3 c = vi_nat::entity_coords(h);
        const float dx = c.x - pc.x, dy = c.y - pc.y, dz = c.z - pc.z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > r2) continue;

        const bool was_obj = vi_nat::is_entity_attached_obj(h);
        const bool in_sc = is_in_scenario(h);
        lock_guest_state(h, true, true);
        vi_nat::clear_last_damage(h);
        if (was_obj) vi_nat::detach_entity(h, true, true);
        if (in_sc) vi_nat::set_immediate_scenario_exit(h);
        vi_nat::clear_secondary_task(h);
        vi_nat::clear_ped_tasks(h, true);
        const bool tilted = level_upright(h);
        vi_nat::set_entity_velocity(h, {0.0f, 0.0f, 0.0f, 0.0f});
        start_on_guest(h, e);

        const bool freeze_now = !was_obj && !in_sc && !tilted && !vi_nat::is_entity_in_air(h);
        if (freeze_now) vi_nat::freeze_entity(h, true);

        GuestState gs{};
        gs.h = h;
        gs.hp = vi_nat::entity_health(h);
        gs.has_hp = true;
        gs.posed = true;
        gs.frozen = freeze_now;
        gs.freeze_at = freeze_now ? 0.0 : (g_clock + 0.45);
        gs.d2 = d2;
        g_guests[k] = gs;
        g_guest_keys.push_back(k);
        ++added;
    }
}

void party_recruit(Ped player)
{
    if (g_sync_emote_idx < 0 || g_sync_emote_idx >= static_cast<int>(g_catalog.size())) return;
    const auto& e = g_catalog[static_cast<size_t>(g_sync_emote_idx)];
    if (!e.party || !e.group.empty()) return;
    if (static_cast<int>(g_guests.size()) >= g_cfg.party_max) return;

    for (auto it = g_injured_until.begin(); it != g_injured_until.end();) {
        if (g_clock >= it->second) it = g_injured_until.erase(it);
        else ++it;
    }

    const Vector3 pc = vi_nat::entity_coords(player);
    const float max_r = static_cast<float>(g_cfg.party_radius);
    std::unordered_set<EntityKey, EntityKeyHash> partner_set;
    for (const auto& p : g_partners) partner_set.insert(key_of(p.h));

    // scan_peds() already returns peds ordered closest-first via native spatial grid (zero entity_coords burst!)
    std::vector<vi_pose::Handle16> raw;
    vi_pose::scan_peds(pose_h(player), pc.x, pc.y, pc.z, max_r, raw);
    std::vector<Ped> native_list;
    if (raw.empty()) vi_nat::get_nearby_peds_seh(player, native_list);

    g_recruit_queue.clear();
    std::unordered_set<EntityKey, EntityKeyHash> seen;
    auto push_cand = [&](Ped h) {
        const EntityKey k = key_of(h);
        if (!h.valid() || h == player || !seen.insert(k).second) return;
        if (g_guests.count(k) || partner_set.count(k) || g_injured_until.count(k)) return;
        g_recruit_queue.push_back(h);
    };
    for (auto rh : raw) push_cand(from_pose_h(rh));
    for (auto nh : native_list) push_cand(nh);
    // Reverse so closest (front of raw) sits at the back for O(1) pop_back()!
    std::reverse(g_recruit_queue.begin(), g_recruit_queue.end());
    drain_recruit_queue(player, 8);
}

// ---- Audio helpers ------------------------------------------------------------------------------

void start_emote_music(const vi_cat::EmoteDef& e)
{
    vi_pose::music_stop();
    if (!g_cfg.music_enabled || e.pose.empty()) return;
    const std::wstring dir = g_paths.rdr_dir + utf8_to_wide(e.id) + L"\\";
    std::wstring intro_w = e.intro_wav ? (dir + L"intro.wav") : L"";
    std::wstring loop_w = e.loop_wav ? (dir + L"loop.wav") : L"";
    if (!intro_w.empty() && !file_exists_w(intro_w)) intro_w.clear();
    if (!loop_w.empty() && !file_exists_w(loop_w)) loop_w.clear();
    if (!intro_w.empty() || !loop_w.empty())
        vi_pose::music_play(intro_w, loop_w, e.loops, g_cfg.music_volume);
}

void stop_player_only(Ped ped)
{
    group_release();
    if (ped.valid()) prop_stop_one(ped);
    if (ped.valid() && g_current_idx >= 0) {
        vi_pose::stop(pose_h(ped));
        vi_nat::set_ik_enabled(ped, true);
        vi_nat::set_player_anim_lock(ped, false);
        if (g_walking || g_walk_primed)
            clear_walk(ped);
    }
    idle_cfg_restore();
    release_rotation(true);
    g_current_idx = -1;
    g_walking = false;
    g_move_t = 0.0;
    g_still_t = 0.0;
    g_has_start_health = false;
}

} // namespace

// ---- Public API ---------------------------------------------------------------------------------

bool init(const KeroseneApiV1* api, const AssetPaths& paths)
{
    g_api = api;
    g_paths = paths;
    g_catalog.clear();
    g_current_idx = -1;
    g_sync_emote_idx = -1;
    g_clock = 0.0;
    g_check_t = 0.0;
    g_recruit_t = 0.0;
    g_resume_grace_t = 0.0;

    // Load ONLY custom .vian emotes that exist on disk (zero stock GTA VI scenarios)
    auto custom = vi_cat::build_custom_emotes();
    for (auto& e : custom) {
        if (vi_pose::clip_exists(e.pose))
            g_catalog.push_back(std::move(e));
    }
    rebuild_wheel_pages();

    // Preload all group emote clips into RAM so group starts have zero disk hitch
    std::vector<std::string> preload_list;
    for (const auto& e : g_catalog) {
        if (e.group.empty()) continue;
        preload_list.push_back(e.pose);
        if (!e.solo.empty()) preload_list.push_back(e.solo);
        if (e.has_jl_clips) {
            preload_list.push_back(e.jl_j2l.player);
            preload_list.push_back(e.jl_j2l.partner);
        }
        for (const auto& r : e.group) preload_list.push_back(r.clip);
    }
    vi_pose::preload(preload_list);
    klog(KEROSENE_LOG_INFO, "vi-emotes: catalog loaded (%zu emotes, %zu wheel pages)", g_catalog.size(), g_pages.size());
    return true;
}

void shutdown()
{
    stop_emote(true);
    idle_cfg_restore();
    release_rotation(false);
    prop_stop_all();
    group_release();
    end_sync();
    drain_release_queue(1024);
    vi_nat::set_time_scale(1.0f);
    g_api = nullptr;
}

Settings& settings() { return g_cfg; }
const AssetPaths& paths() { return g_paths; }
const std::vector<vi_cat::EmoteDef>& catalog() { return g_catalog; }
const std::vector<WheelPage>& wheel_pages() { return g_pages; }

void rebuild_wheel_pages()
{
    g_pages.clear();
    std::vector<int> custom_idx;
    for (size_t i = 0; i < g_catalog.size(); ++i) {
        if (!g_catalog[i].pose.empty())
            custom_idx.push_back(static_cast<int>(i));
    }
    for (size_t off = 0; off < custom_idx.size(); off += 8) {
        WheelPage p{};
        p.title = "EMOTES";
        for (size_t j = off; j < std::min(off + 8, custom_idx.size()); ++j)
            p.emote_indices.push_back(custom_idx[j]);
        g_pages.push_back(std::move(p));
    }
    if (g_pages.empty()) g_pages.push_back({"EMOTES", {}});
}

void show_toast(const std::string& msg, double duration_s)
{
    g_toast.text = msg;
    g_toast.until_t = g_clock + duration_s;
}

const ToastState& toast() { return g_toast; }

void play_ui_sfx(const char* name)
{
    if (!g_cfg.wheel_sfx || !name) return;
    const std::wstring base = g_paths.ui_dir + L"fn\\sfx\\";
    std::wstring f;
    if (std::strcmp(name, "open") == 0) f = base + L"wheel_open.wav";
    else if (std::strcmp(name, "close") == 0) f = base + L"wheel_close.wav";
    else if (std::strcmp(name, "tick") == 0) f = base + L"wheel_tick.wav";
    else if (std::strcmp(name, "select") == 0) f = base + L"wheel_select.wav";
    if (!f.empty() && file_exists_w(f))
        vi_pose::sfx_play(f, 0.55f);
}

void play_emote(int catalog_idx, bool from_sync)
{
    if (catalog_idx < 0 || catalog_idx >= static_cast<int>(g_catalog.size())) return;
    const Ped ped = vi_nat::player_ped();
    if (!ped.valid() || !can_emote(ped)) {
        show_toast("Cannot emote right now", 1.8);
        return;
    }

    const auto& e = g_catalog[static_cast<size_t>(catalog_idx)];
    const bool had_current = (g_current_idx >= 0);

    if (had_current && (g_walking || g_walk_primed))
        clear_walk(ped);
    g_walking = false;
    g_move_t = 0.0;
    g_still_t = 0.0;

    // Exact vi_emotes.luau do_play: ONLY clear tasks if transitioning from idle (never mid-emote switch,
    // which would flash GTA VI's standing idle stance!) and NEVER call set_unarmed!
    if (!had_current)
        vi_nat::clear_ped_tasks(ped, true);

    vi_nat::set_player_anim_lock(ped, true);
    vi_nat::set_ik_enabled(ped, false);
    vi_nat::hold_idle_block(ped);
    idle_cfg_hold(ped);

    // Disable Party Mode when switching to a Group Emote
    if (!e.group.empty() && (g_cfg.party_mode || !g_guests.empty())) {
        end_sync();
        if (g_cfg.party_group_toast) show_toast("Party Mode off (group emote)");
    }

    bool wait_solo = false;
    std::vector<Ped> cands;
    if (!e.group.empty()) {
        cands = find_group_candidates(ped);
        if (cands.empty() && !e.solo.empty() && vi_pose::clip_exists(e.solo))
            wait_solo = true;
    }

    // Pick player clip (character-keyed Jason/Lucia override when applicable)
    std::string player_clip = e.pose;
    std::string jl_dir;
    if (!wait_solo && !e.group.empty() && !cands.empty() && e.has_jl_clips) {
        const PedMetrics pm = measure_ped_size(ped);
        const PedMetrics cm = measure_ped_size(cands[0]);
        jl_dir = jl_dir_from_size(pm.size, cm.size);
        if (jl_dir == "J2L" && e.jl_j2l.player[0]) player_clip = e.jl_j2l.player;
        else if (jl_dir == "L2J" && e.jl_l2j.player[0]) player_clip = e.jl_l2j.player;
    }

    vi_pose::PlayOpts popts{};
    popts.is_player = true;
    vi_pose::play(pose_h(ped), wait_solo ? e.solo : player_clip, popts);

    // Prime traversal walk blend ratio ONCE at start (zero per-frame native query!)
    if (e.walk)
        prime_walk(ped, e.move_speed);

    // Group partners
    if (!e.group.empty() && !wait_solo) {
        group_release();
        g_group_player_clip = player_clip;
        g_group_jl_dir = jl_dir;

        const Vector3 pc = vi_nat::entity_coords(ped);
        const float hd = vi_nat::entity_heading(ped);
        Vector3 fv = vi_nat::entity_forward(ped);
        float fl = std::sqrt(fv.x * fv.x + fv.y * fv.y);
        if (fl < 0.5f) { fv.x = -std::sin(hd); fv.y = std::cos(hd); fl = 1.0f; }
        fv.x /= fl; fv.y /= fl;
        const float ccw_d = (-std::sin(hd) - fv.x) * (-std::sin(hd) - fv.x) + (std::cos(hd) - fv.y) * (std::cos(hd) - fv.y);
        const float cw_d = (std::sin(hd) - fv.x) * (std::sin(hd) - fv.x) + (std::cos(hd) - fv.y) * (std::cos(hd) - fv.y);
        const PedMetrics pm = measure_ped_size(ped);
        float gz = 0.0f;
        const bool has_gz = probe_ground_z(pc.x, pc.y, pc.z, gz);
        const float cap = (has_gz && (pc.z - gz) >= 0.78f && (pc.z - gz) <= 1.18f)
                              ? (pc.z - gz)
                              : (pm.has_drop ? std::clamp(pm.drop + 0.08f, 0.85f, 1.15f) : 1.0f);

        g_group_fr = {pc.x, pc.y, pc.z, hd, fv.x, fv.y, fv.y, -fv.x,
                      (ccw_d <= cw_d) ? 1.0f : -1.0f, pm.size, has_gz ? gz : (pc.z - cap), cap};
        g_has_group_fr = true;
        g_group_fill_at = g_clock + 0.6;

        if (cands.empty() && g_cfg.group_wait_toast)
            show_toast(e.label + ": nobody within 3 m yet");
        const size_t n_roles = std::min(e.group.size(), cands.size());
        for (size_t ri = 0; ri < n_roles; ++ri)
            partner_add(e, g_group_fr, ri, cands[ri]);
    } else {
        if (!g_partners.empty() || g_has_group_fr)
            group_release();
        if (wait_solo) {
            g_group_waiting = true;
            g_group_wait_at = g_clock + 0.30;
            if (g_cfg.group_wait_toast)
                show_toast(e.label + ": waiting for someone within 3 m");
        }
    }

    g_last_idx = catalog_idx;
    g_current_idx = catalog_idx;
    g_current_t = 0.0;
    g_start_health = vi_nat::entity_health(ped);
    g_has_start_health = true;

    prop_start(ped, e, true);

    if (wait_solo) vi_pose::music_stop();
    else start_emote_music(e);

    // Party Mode / NPC Sync recruitment or seamless switch
    if (!wait_solo && e.group.empty() && (g_cfg.party_mode || !g_guests.empty() || (g_cfg.party_auto && e.party))) {
        if (g_sync_emote_idx != catalog_idx || (!from_sync && !g_guests.empty()))
            switch_guests(catalog_idx);
        g_sync_emote_idx = catalog_idx;
        if (!from_sync) {
            party_recruit(ped);
            g_recruit_t = std::max(g_recruit_t, kRescanInterval - 0.15);
        }
    }
}

void play_last_or_first()
{
    if (g_catalog.empty()) return;
    if (g_current_idx >= 0) {
        stop_emote(false);
        return;
    }
    play_emote(std::clamp(g_last_idx, 0, static_cast<int>(g_catalog.size()) - 1));
}

void stop_emote(bool everyone)
{
    const Ped ped = vi_nat::player_ped();
    stop_player_only(ped);
    if (everyone || (!g_cfg.party_mode && g_guests.empty())) {
        vi_pose::music_stop();
        end_sync();
    }
}

void reset_unstuck()
{
    const Ped ped = vi_nat::player_ped();
    group_release();
    idle_cfg_restore();
    release_rotation(false);
    if (ped.valid()) vi_pose::clear_hand_ik(pose_h(ped));
    prop_stop_all();
    vi_pose::stop_all();
    vi_pose::music_stop();
    vi_nat::set_time_scale(1.0f);
    if (ped.valid() && vi_nat::entity_exists(ped)) {
        vi_nat::set_ik_enabled(ped, true);
        vi_nat::set_player_anim_lock(ped, false);
        clear_walk(ped);
        vi_nat::freeze_entity(ped, false);
        vi_nat::clear_ped_tasks(ped, true);
        level_upright(ped);
    }
    g_current_idx = -1;
    g_walking = false;
    g_move_t = 0.0;
    g_still_t = 0.0;
    g_has_start_health = false;
    end_sync();
    show_toast("Reset: emote & NPC sync stopped", 2.0);
}

void set_party_mode(bool on)
{
    const Ped ped = vi_nat::player_ped();
    if (!on) {
        if (g_current_idx < 0) vi_pose::music_stop();
        end_sync();
        if (g_cfg.show_hud) show_toast("NPC sync: OFF", 1.8);
        return;
    }
    const int target_idx = (g_current_idx >= 0) ? g_current_idx : g_last_idx;
    if (target_idx < 0 || target_idx >= static_cast<int>(g_catalog.size())) {
        show_toast("Play an emote first", 1.8);
        return;
    }
    g_cfg.party_mode = true;
    play_emote(target_idx, true);
    if (g_current_idx != target_idx) {
        g_cfg.party_mode = false;
        return;
    }
    g_sync_emote_idx = target_idx;
    if (ped.valid()) {
        party_recruit(ped);
        g_recruit_t = std::max(g_recruit_t, kRescanInterval - 0.15);
    }
    if (g_cfg.show_hud) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "NPC sync: %zu dancing with you", g_guests.size());
        show_toast(buf, 2.0);
    }
}

void toggle_party_mode()
{
    if (g_cfg.party_mode || !g_guests.empty()) set_party_mode(false);
    else set_party_mode(true);
}

void apply_music_volume()
{
    vi_pose::music_set_volume(g_cfg.music_enabled ? g_cfg.music_volume : 0.0f);
}

int current_emote_idx() { return g_current_idx; }
bool is_emoting() { return g_current_idx >= 0; }
bool is_walking() { return g_walking; }
bool is_party_on() { return g_cfg.party_mode || !g_guests.empty(); }
int party_guest_count() { return static_cast<int>(g_guests.size()); }
int group_partner_count() { return static_cast<int>(g_partners.size()); }
double clock_now() { return g_clock; }
bool is_in_pause_grace() { return vi_pose::is_paused() || g_resume_grace_t > 0.0; }

bool is_wheel_blocked()
{
    if (vi_pose::is_shop_open()) return true;
    const Ped ped = vi_nat::player_ped();
    if (!ped.valid() || !vi_nat::entity_exists(ped) || vi_nat::is_entity_dead(ped)) return true;
    if (!g_cfg.wheel_in_vehicle && vi_nat::is_ped_in_vehicle(ped, true)) return true;
    if (g_cfg.block_scripted_cam) {
        if (!vi_nat::is_gameplay_cam_rendering() ||
            vi_nat::is_interp_script_cams() ||
            vi_nat::is_gameplay_hint_active() ||
            vi_nat::is_cutscene_playing())
            return true;
    }
    if (vi_nat::is_in_scripted_action(ped) ||
        vi_nat::is_entity_in_item_interaction(ped) ||
        vi_nat::is_phone_active(ped))
        return true;
    if (!vi_nat::is_player_playing()) return true;
    return false;
}

std::string emote_icon_path_utf8(int catalog_idx)
{
    if (catalog_idx < 0 || catalog_idx >= static_cast<int>(g_catalog.size())) return {};
    const auto& e = g_catalog[static_cast<size_t>(catalog_idx)];
    if (e.pose.empty()) return {};
    const std::wstring w = g_paths.rdr_dir + utf8_to_wide(e.id) + L"\\icon.png";
    if (file_exists_w(w)) return wide_to_utf8(w);
    return {};
}

void tick(double dt, bool wheel_open)
{
    if (dt > 0.35) g_resume_grace_t = std::max(g_resume_grace_t, 0.25);
    const double step = (dt > 0.0 && dt < 0.5) ? dt : (1.0 / 60.0);
    g_clock += step;

    vi_pose::tick(step, nullptr);
    prop_tick();

    if (vi_pose::is_paused()) {
        g_resume_grace_t = 0.25;
        g_move_t = 0.0;
        g_still_t = 0.0;
        return;
    }
    if (g_resume_grace_t > 0.0) {
        g_resume_grace_t = std::max(0.0, g_resume_grace_t - step);
        g_move_t = 0.0;
        g_still_t = 0.0;
        return;
    }

    const Ped ped = vi_nat::player_ped();
    if (!ped.valid() || !vi_nat::entity_exists(ped)) return;

    // Drain per-frame time-budgeted Party Mode queues (<2ms total per frame, zero stutters!)
    if (!g_release_queue.empty()) drain_release_queue(14);
    if (!g_switch_queue.empty()) drain_switch_queue(10);
    if (!g_recruit_queue.empty()) drain_recruit_queue(ped, 8);

    // Restore idle-stance flags / rotation lock immediately if emote ended or player ped swapped
    if (g_idle_cfg_ped.valid() && !(g_current_idx >= 0 && ped == g_idle_cfg_ped))
        idle_cfg_restore();
    if ((g_rot_task_ped.valid() || g_has_heading_lock) && g_current_idx < 0)
        release_rotation(true);

    if (g_current_idx >= 0 && g_current_idx < static_cast<int>(g_catalog.size())) {
        const auto& e = g_catalog[static_cast<size_t>(g_current_idx)];
        g_current_t += step;

        // Per-frame IK disable + idle stance block + PCF_BlockFidgets/PCF_IgnorePlayWaitStancesInPlace
        vi_nat::set_ik_enabled(ped, false);
        vi_nat::hold_idle_block(ped);
        idle_cfg_hold(ped);

        // Movement input: exact 1:1 vi_emotes.luau lines 4305-4332 & 4497-4502
        bool mv_fwd = false, mv_other = false;
        if (!wheel_open)
            vi_wheel::get_move_input(mv_fwd, mv_other);

        if (g_cfg.cancel_on_move && !wheel_open) {
            const bool can_walk = e.walk;
            if (mv_other && (!can_walk || e.forward_only)) {
                g_move_t += step;
                if (g_move_t > 0.12) { stop_emote(false); return; }
            } else if (mv_fwd && !can_walk) {
                g_move_t += step;
                if (g_move_t > 0.12) { stop_emote(false); return; }
            } else if ((mv_fwd || mv_other) && can_walk) {
                g_move_t = 0.0;
                g_still_t = 0.0;
                if (!g_walking) do_walk(ped, true);
            } else {
                g_move_t = 0.0;
                if (g_walking) {
                    g_still_t += step;
                    if (g_still_t > 0.12) {
                        g_still_t = 0.0;
                        do_walk(ped, false);
                    }
                }
            }
        }

        hold_rotation(ped, mv_fwd || mv_other);
        if (e.walk)
            tick_walk(ped, e, g_walking);
        if (g_has_group_fr && !g_partners.empty())
            touch_tick(ped);

        // One-shot emote completion (exact vi_emotes.luau lines 4507-4510)
        const float one_shot = (e.intro_s > 0.0f) ? e.intro_s : e.loop_s;
        if (!e.loops && one_shot > 0.05f && g_current_t > static_cast<double>(one_shot) + 0.10 && !g_group_waiting) {
            stop_emote(false);
            return;
        }
    }

    // 0.15s periodic checks (exact vi_emotes.luau lines 4513-4539)
    g_check_t += step;
    if (g_check_t >= 0.15) {
        g_check_t = 0.0;
        if (g_current_idx >= 0) {
            vi_nat::set_player_anim_lock(ped, true);
            const int hp = vi_nat::entity_health(ped);
            const bool hurt = g_has_start_health && hp < g_start_health;
            if (!can_emote(ped) || is_ped_busy(ped) || hurt) {
                stop_emote(false);
                return;
            }
        }
        if (g_sync_emote_idx >= 0 && !g_guest_keys.empty())
            party_watch_tick(ped);
        if (!g_partners.empty())
            group_watch_tick(ped);
        if (g_has_group_fr)
            group_fill_tick(ped);
        if (g_group_waiting && g_clock >= g_group_wait_at) {
            g_group_wait_at = g_clock + 0.30;
            if (!find_group_candidates(ped).empty()) {
                const int idx = g_current_idx;
                g_group_waiting = false;
                play_emote(idx);
                return;
            }
        }
    }

    // 1.0s full-area NPC rescan while Party Mode is active (only start a new scan once queue drained)
    g_recruit_t += step;
    if (g_recruit_t >= kRescanInterval) {
        g_recruit_t = 0.0;
        if (g_sync_emote_idx >= 0 && g_recruit_queue.empty() &&
            (g_current_idx >= 0 || g_cfg.party_mode || !g_guests.empty()))
            party_recruit(ped);
    }
}

} // namespace vi_rt
