// vi-emotes-pose.asi - VI Emotes pose engine for VISE (GTA VI 1.0.2.1, experimental)
//
// Plays VI Emotes pose clips (.vian: RDR2 emotes, or Unity humanoid animations) on the player
// and on up to 511 other peds at once (NPC sync). The Luau mod sends
//   vise.events.emit("vi_emotes:pose", { cmd = "play", clip = "floss", ped = <hex handle>,
//                                        loop = "1" (start at the loop, no intro), sync = "1" (same timing
//                                        as another ped already doing this clip) })
//   vise.events.emit("vi_emotes:pose", { cmd = "stop", ped = <hex handle> })   (no ped: stop everyone)
//
// How: hooks on the ped cloth job (0x048B0590) and pose pass (eval_pose, RVA 0x04DA5740,
// see VISE's docs/re-deep/skeleton-pose-1.0.2.1.md) write the clip's bone rotations and
// grounded body offset into the animation frame channels just before cloth simulation and
// forward kinematics run. Every bone the clip does not move, collision and the ped's world
// position stay the game's. Also forwards mouse wheel ticks while the emote wheel is open.
//
// Clips: <game>/scripts/vi_emotes/poses/<clip>.vian, then <game>/scripts/vi_emotes/fortnite/poses/

#include <vise.hpp>

#include "pose_core.hpp"
#include "music_core.hpp"
#include "loop_fix.hpp"

#include <windows.h>
#include <intrin.h>
#include <xaudio2.h>

#pragma comment(lib, "user32.lib")

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_set>
#include <vector>

namespace {

using namespace vip;

// ---- game build 1.0.2.1 ------------------------------------------------------------------------
constexpr uint64_t kEvalPoseRva = 0x04DA5740u;
constexpr uint8_t kEvalPoseStart[] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53};
// Fast/LOD pose job (runs instead of eval_pose for crowd/distant peds with skel_comp[0x71] != 0)
constexpr uint64_t kFastPoseJobRva = 0x048AB040u;
constexpr uint8_t kFastPoseJobStart[] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53};
// Cloth simulation job that runs before eval_pose and reads the ped's animation frame
constexpr uint64_t kClothJobRva = 0x048B0590u;
constexpr uint8_t kClothJobStart[] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53};
// crExpressions job (computes MH_* muscle helpers & RB_* roll bones from SKEL_* channels in frame)
constexpr uint64_t kExprJobRva = 0x0435EC20u;
constexpr uint8_t kExprJobStart[] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC};
// ECS component type index for skeleton component (verified via enqueue_pose at 0x048AA630)
constexpr uint64_t kSkelCompIdxRva = 0x0AB7F600u;
// Official GTA VI spatial ped grid (verified via PED::GET_CLOSEST_PED at 0x04BEB910 -> 0x04F8D270)
constexpr uint64_t kPedSpatialGridPtrRva = 0x0AB72E08u;
// Global entity pool table g_EntityPools[32] (verified via PED::GET_PED_NEARBY_PEDS at 0x04BEAE36)
constexpr uint64_t kEntityPoolsRva = 0x0ABBE7C0u;

struct GameFn {
    uint64_t rva;
    uint8_t start[10];
};
// handle -> entity pointer (what every native that takes a ped handle calls)
constexpr GameFn kHandleToEntity{0x0526E340u, {0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8, 0x86, 0x8F, 0x1C, 0xFB}};
// entity pointer -> 16-byte script handle (called by PED::GET_PED_NEARBY_PEDS at 0x04BEAF12)
constexpr GameFn kEntityToHandle{0x01FBBAC0u, {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0xC5, 0xF8, 0x57}};
// CPed* -> pose state (the rcx of eval_pose)
constexpr GameFn kPedSkeleton{0x04E258A0u, {0x56, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x89, 0xCE, 0xE8, 0x43}};
// CPed*, bone tag (joaat of "SKEL_...") -> bone index (PED::GET_PED_BONE_INDEX's body)
constexpr GameFn kBoneIndex{0x04BEA240u, {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x85, 0xC9, 0x74}};
// pose state, bone -> parent bone or -1
constexpr GameFn kParentOf{0x04DA5A50u, {0x4C, 0x8B, 0x41, 0x18, 0x8B, 0x81, 0xD0, 0x01, 0x00, 0x00}};
// enqueue_pose signature check (confirms kSkelCompIdxRva and job/owner offsets on 1.0.2.1)
constexpr GameFn kEnqueuePose{0x048AA630u, {0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x20}};
// Spatial ped grid query & entity pool signature checks (confirm offsets on 1.0.2.1)
constexpr GameFn kGetClosestPedBody{0x04BEB910u, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57}};
constexpr GameFn kQueryPedGrid{0x04F8D270u, {0x48, 0x83, 0xEC, 0x58, 0xC4, 0xE2, 0x79, 0x18, 0xC2, 0x4C}};
constexpr GameFn kGetNearbyPedsBody{0x04BEAD50u, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57}};

// Engine pause flags (GTA VI 1.0.2.1):
//   0x07446278: fwTimer::sm_uPauseFlags (set by Pause Menu UIApp 0x02356950 -> AddPauseReason(1))
//   0x0ABBE2E0: fwTimer::sm_bUserPause  (set by MISC::SET_GAME_PAUSED)
//   0x0ABBE2E1: fwTimer::sm_bSystemPause (set by system pause 0x008788B0)
//   0x074F8AB8: Audio engine singleton pointer; *(uint32_t*)(aud + 0x0C) & 0x0C is Pause/System audio mute mask
constexpr uint64_t kPauseTimerFlagRva = 0x07446278u;
constexpr uint64_t kPauseUserFlagRva = 0x0ABBE2E0u;
constexpr uint64_t kPauseSysFlagRva = 0x0ABBE2E1u;
constexpr uint64_t kAudioEnginePtrRva = 0x074F8AB8u;
constexpr GameFn kPauseTimerFn{0x04F7B6A0u, {0x80, 0x3D, 0xD1, 0xAB, 0x4C, 0x02, 0x00, 0x0F, 0x95, 0xC0}};
constexpr GameFn kPauseUserFn{0x0523C900u, {0x8A, 0x05, 0xDA, 0x19, 0x98, 0x05, 0xC3, 0xCC, 0xCC, 0xCC}};
constexpr GameFn kPauseSysFn{0x0523C910u, {0x0F, 0xB6, 0x05, 0xCA, 0x19, 0x98, 0x05, 0xC3, 0xCC, 0xCC}};
constexpr GameFn kAudioEngineFn{0x052459F0u, {0x48, 0x8B, 0x05, 0xC1, 0x30, 0x2B, 0x02, 0xC3, 0xCC, 0xCC}};

// Engine shop menu / UI state (GTA VI 1.0.2.1):
//   0x03E8E790: MISC::_ON_SHOP_MENU_TOGGLED(bool open)
//   0x068BECC0: g_CurrentShopHash (0xFFFFFFFF outside shops; set by _TELEMETRY_SHOP_ENTRY, cleared by _TELEMETRY_SHOP_EXIT)
//   0x0AB73228: UI state singleton pointer (+0x3128 ui_state, +0x311C script_ui_state_hash)
constexpr uint64_t kShopToggleRva = 0x03E8E790u;
constexpr uint8_t kShopToggleStart[] = {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x83, 0x79, 0x10, 0x00, 0x48, 0x89};
constexpr uint64_t kCurrentShopHashRva = 0x068BECC0u;
constexpr uint64_t kUiStateMgrPtrRva = 0x0AB73228u;
constexpr GameFn kShopEntryFn{0x026332B0u, {0x89, 0x0D, 0x0A, 0xBA, 0x28, 0x04, 0xC5, 0xF8, 0x10, 0x02}};
constexpr GameFn kShopExitFn{0x05EB7C00u, {0xC5, 0xF8, 0x57, 0xC0, 0xC7, 0x05, 0xB2, 0x70, 0xA0, 0x00}};
constexpr GameFn kUiStateFn{0x05F360A0u, {0x48, 0x8B, 0x05, 0x81, 0xD1, 0xC3, 0x04, 0x89, 0x88, 0x28}};

using NativeWrapFn = void(void* ctx);

using EvalPoseFn = uintptr_t(void* state, float* frame, uint8_t* records, uintptr_t defaults);
using JobFn = uint8_t(void* job);
using HandleToEntityFn = void*(const void* handle16);
using EntityToHandleFn = void(void* entity, void* out_handle16, int type);
using PedSkeletonFn = void*(void* ped);
using BoneIndexFn = int(void* ped, uint32_t tag);
using ParentOfFn = int(void* state, int bone);
using QueryPedGridFn = int(void* grid, const float* center_vec4, float radius, void* out_entries, int max_results, uint8_t flag);

enum PassKind : int { kPassPose = 0, kPassCloth = 1, kPassExpr = 2, kPassFastPose = 3 };

constexpr float kBlendIn = 0.30f;
constexpr float kBlendSwitch = 0.30f; // smooth switch so cloth sleeves don't snag on fast arm whips
constexpr float kBlendOut = 0.35f;
constexpr float kHelperFadeIn = 0.40f; // guard mode: arm helpers ease from bind back to live after a blend/switch
constexpr int kMaxBones = 4096;
constexpr int kSlots = 768;
constexpr double kDormantMax = 30.0;  // s an NPC slot waits (in sync) for a skeleton before reporting `lost`
constexpr double kFreeAfter = 5.0;    // seconds a retired Active waits before it is freed

// ---- shared between the script tick (writer) and the pose threads (readers) ---------------------

struct Active {
    std::shared_ptr<const Clip> clip_ref; // keeps the clip alive; pose threads use `clip`
    const Clip* clip = nullptr;
    std::string clip_name;
    std::vector<int> entry_bone;
    int skel_root_bone = -1;
    int rb_arm[2]{-1, -1};            // RB_L_ArmRoll, RB_R_ArmRoll (for LOD NPCs without crExpressions)
    int rb_fore[2]{-1, -1};           // RB_L_ForeArmRoll, RB_R_ForeArmRoll (for LOD NPCs without crExpressions)
    // Unwritten shoulder/arm helper bones (subtrees under clavicles, upperarms, forearms, hands)
    std::vector<int> arm_helpers;
    std::vector<Q> bind_scale;        // per bone: default scale float4 from def+0x20 (verified 0x04DA5AC9)
    const uint8_t* hlp_cached_records = nullptr;
    int hlp_cached_rec_n = 0;
    std::vector<int> hlp_rot_idx;
    std::vector<int> hlp_pos_idx;
    std::vector<int> hlp_scl_idx;
    std::atomic<float> mt_hlp_deg{0.0f};
    std::atomic<float> mt_hlp_mm{0.0f};
    std::atomic<float> mt_hlp_scl{0.0f};
    // Loop-1 vs Loop-N full 817-bone diff + loop-wrap & post-blend cloth/expression solver reset
    bool blend_reset_done = false;
    double hlp_live_t = -1.0;
    bool fixed_facing = false;        // group emote partner: face the entity heading, never the live pose's 180 flip
    double dormant_t = 0.0;           // wall time this NPC slot went dormant (state == nullptr: no skeleton yet)
    std::atomic<int> seen{0};         // pose/fast-pose passes that matched this slot's skeleton
    std::atomic<int> bail{0};         // why apply() last gave up: 1 prep, 2 frame, 3 bone count, 4 posed mask
    int dg_seen = -1;                 // script tick: last seen `seen`
    double dg_seen_t = 0.0;           // wall time `seen` last advanced
    int dg_calls = -1;                // NPC diagnostics (script tick only): last seen pose-pass call count
    double dg_prog_t = 0.0;           // wall time the pose pass last advanced for this slot         // anim time the emote reached full weight (guard-mode helper fade-in)
    int last_loop_idx = 0;
    bool snap_taken = false;
    double snap_phase = -1.0;
    int snap_loop_idx = 0;
    std::vector<Q> snap_rot;
    std::vector<V3> snap_pos;
    std::vector<uint8_t> snap_has_r;
    std::vector<uint8_t> snap_has_p;
    std::atomic<bool> diff_ready{false};
    std::string diff_report;
    void* ped = nullptr;
    void* state = nullptr;
    uint8_t handle[16]{};
    double t_start = 0;               // clip playback clock origin (synced/phase-matched)
    double t_origin = 0.0;            // original emote clock origin (preserved across stand<->walk keep_phase)
    double origin_intro = -1.0;       // 1.0.59: intro length (s) of the timeline t_origin belongs to; <0 = this clip's
    double t_created = 0;             // wall-clock creation time (drives blend-in and timeout)
    float blend_in = kBlendIn;
    std::atomic<float> rate{1.0f};    // playback speed multiplier (walking stride sync)
    std::atomic<float> prop_ground{std::numeric_limits<float>::quiet_NaN()};
    bool rate_driven = false;
    double anim_t = 0.0;
    double last_eval_now = 0.0;
    std::atomic<double> t_stop{0};    // 0 while playing (anim clock)
    std::atomic<double> t_stop_wall{0}; // wall-clock stop time for guaranteed retirement
    std::atomic<bool> finished{false};
    std::atomic<int> in_use{0};       // pose threads inside apply()
    double retired_at = 0;

    std::mutex mtx;                   // pose threads: prepare / evaluate one at a time
    std::atomic<int> prep{0};         // 0 not yet, 1 ready, -1 failed
    Skeleton skel;
    Retarget rt;
    std::vector<Q> live_lrot;         // cached standing idle rotations for seamless clip switches
    std::vector<V3> live_lpos;        // cached standing idle positions for seamless clip switches
    std::vector<int> chosen_pos;      // cached body offset bone indices
    bool live_legs_complete = false;
    std::vector<Q> rot;
    std::vector<V3> pos;
    std::vector<int> rot_index;       // per written bone: frame float index, -1 = cannot write
    std::vector<int> shared_check;
    std::vector<int> masked;
    std::vector<uint8_t> writable;    // per written bone: 1 if actually writable into frame
    std::vector<Q> fallback_lrot;     // per written bone: actual local rot when writable == 0
    std::vector<uint8_t> posed_mask;  // per bone: 1 if slot_table[b] != -1

    // filled by the pose thread, logged by the tick
    std::atomic<int> calls{0};
    std::atomic<int> cloth_calls{0};
    std::atomic<int> expr_calls{0};
    std::atomic<int> job_skips{0};
    std::atomic<int> written{0};
    std::atomic<bool> pose_applied{false};
    std::atomic<int> pos_written{0};
    std::atomic<int> no_track{0};
    std::atomic<int> shared{0};
    std::atomic<bool> reported{false};
    std::string note;
};

struct HandIKSlot {
    std::atomic<float> dx{0.0f};      // ped canonical body frame: +X right (m)
    std::atomic<float> dy{0.0f};      // ped canonical body frame: +Y forward (m)
    std::atomic<float> dz{0.0f};      // ped canonical body frame: +Z up (m)
    std::atomic<float> w{0.0f};       // 0..1 blend weight
    std::atomic<double> stamp{0.0};   // anim_now_s() of last update (auto-decays if stale)
};

struct Slot {
    std::atomic<Active*> cur{nullptr};
    std::atomic<Active*> prev{nullptr}; // the clip it is blending away from
    std::mutex frame_mtx;               // serializes per-ped frame writes across worker threads
    const float* last_frame = nullptr;  // per-frame dedup: avoids compounding slerps across cloth/expr/pose passes
    double last_write_time = 0.0;
    int last_ch_idx = -1;
    uint32_t last_ch_bits[4]{};
    // Cloth/expression solver reset wave (sets [solver+0x207] |= 0x10 on each distinct solver once per wave)
    std::atomic<uint32_t> reset_gen{0};
    uint32_t reset_done_gen = 0;
    void* reset_done_solvers[8]{};
    int reset_done_cnt = 0;
    double rearm_t = 0.0;               // script tick: wall time this slot was last re-armed (stale recovery)
    HandIKSlot hand_ik[2];              // 0 = L arm, 1 = R arm (group emote height-aware 3D hand contact IK)
};

struct Plugin {
    vise::Host host{nullptr};
    uint64_t base = 0;
    vise_handle_t hook{}, fast_pose_hook{}, cloth_hook{}, expr_hook{}, shop_toggle_hook{}, tick{}, sub{};
    EvalPoseFn* original = nullptr;
    JobFn* fast_pose_original = nullptr;
    JobFn* cloth_original = nullptr;
    JobFn* expr_original = nullptr;
    NativeWrapFn* shop_toggle_original = nullptr;
    HandleToEntityFn* handle_to_entity = nullptr;
    EntityToHandleFn* entity_to_handle = nullptr;
    PedSkeletonFn* ped_skeleton = nullptr;
    BoneIndexFn* bone_index = nullptr;
    ParentOfFn* parent_of = nullptr;
    QueryPedGridFn* query_ped_grid = nullptr;
    bool ped_grid_ready = false;
    bool ped_pool_ready = false;
    int last_scan_total = -1;
    std::atomic<int> cloth_d2_4{0};
    std::atomic<int> cloth_sig_miss{0};
    std::atomic<int> cloth_resets{0};
    std::atomic<int> npc_cloth_hits{0};
    Slot slots[kSlots];
    std::atomic<int> slot_hi{0};      // highest active slot index + 1 (fast scan on pose/cloth/expr hooks)
    std::vector<Active*> retired;     // freed by the tick once no pose thread can hold them
    std::mutex clips_mtx;
    std::map<std::string, std::shared_ptr<const Clip>> clips; // loaded clips (shared with background preloader)
    std::map<std::string, double> clip_used;
    std::atomic<bool> preload_stop{false};
    std::atomic<int> preload_done_cnt{-1};
    HANDLE preload_thread = nullptr;
    std::vector<std::wstring> poses_dirs;
    std::wstring scripts_dir;
    double log_t = 0;
    double dg_t = 0;                       // NPC slot diagnostics timer
    double stale_t = 0;                    // stale NPC report timer
    std::atomic<int> dg_lost{0}, dg_rebind{0}, dg_reject{0}, dg_dormant{0}, dg_rearm{0}, dg_rearm_bc{0};

    // v1.2.1 arm tuning (<game>/plugins/vi-emotes-pose.ini, [arms]; re-read on every player `play`)
    std::wstring ini_path;
    std::atomic<bool> arm_elbow_hinge{false};  // v1.2 forced elbow hinge + GTA VI bind forearm twist
    std::atomic<bool> arm_clav_clamp{false};   // v1.2 clavicle soft-clamp (~32 deg from bind)
    std::atomic<bool> finger_game_palm{true};  // v1.0.51 game metacarpals + clip-local fingers
    std::atomic<int> arm_helper_mode{1};       // 0 = live helpers (v1.1.1), 1 = guard runaway helpers, 2 = full bind reset (v1.2)
    std::atomic<float> arm_helper_max_deg{75.0f};
    std::atomic<float> arm_helper_max_mm{80.0f};
    std::atomic<bool> diag_loop_diff{false};
    std::string arm_cfg_logged;

    // Shared pausable clock (freezes both animation playback and music on game pause)
    std::mutex pause_mtx;
    bool pause_flags_ready = false;
    bool audio_pause_ready = false;
    std::atomic<bool> paused{false};
    std::atomic<bool> luau_paused{false};
    std::atomic<bool> engine_paused{false};
    std::atomic<double> pause_start{0.0};
    std::atomic<double> pause_accum{0.0};
    std::atomic<uint32_t> last_pause_flags{0};
    std::atomic<double> last_resume_dt{-1.0};
    std::atomic<bool> pause_stop{false};
    HANDLE pause_thread = nullptr;
    bool last_reported_paused = false;

    // Mouse wheel hook & universal other-mod input gate while the emote wheel is open
    std::atomic<bool> wheel_open{false};
    std::atomic<bool> wheel_hold{false};
    std::atomic<uint64_t> wheel_lock_until_ms{0};
    std::atomic<int> wheel_accum{0};
    std::atomic<int> mouse_dx{0};
    std::atomic<int> mouse_dy{0};
    std::atomic<int> mouse_lmb{0};
    std::atomic<int> mouse_rmb{0};
    std::atomic<bool> swallowed_lmb{false};
    std::atomic<bool> swallowed_rmb{false};
    std::atomic<bool> ll_need_reset{true};
    std::atomic<uint64_t> mouse_last_raw_ms{0};
    std::atomic<uint32_t> mouse_src_mask{0};
    uint32_t mouse_src_logged = 0;
    DWORD self_pid = 0;
    DWORD wheel_tid = 0;
    HANDLE wheel_thread = nullptr;

    // Engine shop menu / UI state watcher (blocks emote wheel in clothing stores, barbers, shops)
    bool shop_hash_ready = false;
    bool ui_state_ready = false;
    std::atomic<bool> shop_menu_open{false};
    bool last_reported_shop = false;
    bool last_reported_in_shop = false;
    uint32_t last_ui_state = 0;
    uint32_t last_script_ui_hash = 0;
};

// ---- Sample-accurate XAudio2 emote music player (supports true pause/resume & gapless loops) ----

struct WavData {
    WAVEFORMATEX fmt{};
    std::vector<uint8_t> pcm;
    uint32_t loop_begin = 0, loop_length = 0; // sample frames; 0 = all of it
};

float match_to_dance(const std::wstring& wav_path, WavData& intro, WavData& loop, bool& has_intro, bool has_loop, bool& matched);

bool load_wav_file(const std::wstring& path, WavData& out)
{
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f)
        return false;
    uint8_t riff[12]{};
    bool ok = (std::fread(riff, 1, 12, f) == 12 && std::memcmp(riff, "RIFF", 4) == 0 &&
               std::memcmp(riff + 8, "WAVE", 4) == 0);
    bool have_fmt = false;
    bool have_data = false;
    while (ok && (!have_fmt || !have_data)) {
        uint8_t chdr[8]{};
        if (std::fread(chdr, 1, 8, f) != 8)
            break;
        uint32_t csz = 0;
        std::memcpy(&csz, chdr + 4, 4);
        if (std::memcmp(chdr, "fmt ", 4) == 0 && csz >= 16 && csz <= 1024) {
            std::vector<uint8_t> fb(csz);
            if (std::fread(fb.data(), 1, csz, f) != csz) {
                ok = false;
                break;
            }
            std::memset(&out.fmt, 0, sizeof(out.fmt));
            std::memcpy(&out.fmt, fb.data(), std::min<size_t>(csz, sizeof(WAVEFORMATEX)));
            out.fmt.cbSize = 0;
            if ((out.fmt.wFormatTag == WAVE_FORMAT_PCM || out.fmt.wFormatTag == WAVE_FORMAT_IEEE_FLOAT) &&
                out.fmt.nChannels >= 1 && out.fmt.nChannels <= 8 && out.fmt.nSamplesPerSec >= 8000)
                have_fmt = true;
        } else if (std::memcmp(chdr, "data", 4) == 0 && csz > 0 && csz < 128u * 1024u * 1024u) {
            out.pcm.resize(csz);
            if (std::fread(out.pcm.data(), 1, csz, f) != csz) {
                ok = false;
                break;
            }
            have_data = true;
        } else {
            if (std::fseek(f, static_cast<long>(csz), SEEK_CUR) != 0)
                break;
        }
        if (csz & 1u)
            std::fseek(f, 1, SEEK_CUR);
    }
    std::fclose(f);
    return ok && have_fmt && have_data;
}

// Where the music is heard from. The default is the file's own stereo, wide open.
struct MusicPlace {
    float left = 1.0f;       // 0..1 per ear
    float right = 1.0f;
    float spread = 1.0f;     // 1 = the file's own stereo, 0 = mono
    float cutoff = 20000.0f; // low-pass, Hz
};

class MusicPlayer {
    using XAudio2CreateFn = HRESULT(WINAPI*)(IXAudio2**, UINT32, XAUDIO2_PROCESSOR);

    struct LoadReq {
        uint64_t gen = 0;
        std::wstring intro_path;
        std::wstring loop_path;
        bool should_loop = true;
        bool gapless = false;
    };

    std::mutex mtx_;
    std::mutex req_mtx_;
    HANDLE req_ev_ = nullptr;
    HANDLE loader_thread_ = nullptr;
    bool stop_loader_ = false;
    bool has_req_ = false;
    bool stop_voice_req_ = false;
    uint64_t stop_gen_ = 0;
    LoadReq pending_req_{};
    std::atomic<uint64_t> latest_gen_{0};

    HMODULE dll_ = nullptr;
    IXAudio2* xa_ = nullptr;
    IXAudio2MasteringVoice* master_ = nullptr;
    IXAudio2SourceVoice* voice_ = nullptr;
    WavData intro_{};
    WavData loop_{};
    bool has_intro_ = false;
    bool has_loop_ = false;
    bool pending_loop_switch_ = false;
    bool should_loop_ = true;
    bool gapless_ = false;
    float speed_ = 1.0f; // keeps an imported song in step with its dance
    bool paused_ = false;
    uint64_t active_gen_ = 0;
    float vol_ = 0.55f;
    MusicPlace place_{};

    static DWORD WINAPI loader_proc(LPVOID param)
    {
        static_cast<MusicPlayer*>(param)->loader_loop();
        return 0;
    }

    void loader_loop()
    {
        for (;;) {
            WaitForSingleObject(req_ev_, INFINITE);
            for (;;) {
                bool do_stop_voice = false;
                uint64_t sgen = 0;
                LoadReq req{};
                {
                    std::unique_lock lk(req_mtx_);
                    if (stop_loader_)
                        return;
                    if (stop_voice_req_) {
                        stop_voice_req_ = false;
                        do_stop_voice = true;
                        sgen = stop_gen_;
                    } else if (!has_req_) {
                        break;
                    } else {
                        req = std::move(pending_req_);
                        has_req_ = false;
                    }
                }
                if (do_stop_voice) {
                    if (sgen != latest_gen_.load(std::memory_order_acquire))
                        continue;
                    std::unique_lock lock(mtx_);
                    if (sgen != latest_gen_.load(std::memory_order_acquire))
                        continue;
                    stop_voice_locked();
                    paused_ = false;
                    continue;
                }
                if (req.gen != latest_gen_.load(std::memory_order_acquire))
                    continue;
                // Disk I/O runs completely off the game tick thread with zero locks held
                WavData in_w{}, lp_w{};
                bool hi = !req.intro_path.empty() && load_wav_file(req.intro_path, in_w);
                if (req.gen != latest_gen_.load(std::memory_order_acquire))
                    continue;
                const bool hl = !req.loop_path.empty() && load_wav_file(req.loop_path, lp_w);
                if (req.gen != latest_gen_.load(std::memory_order_acquire))
                    continue;
                if (!hi && !hl)
                    continue;
                bool matched = false;
                const float speed = req.gapless && req.should_loop && hl
                                        ? match_to_dance(req.loop_path, in_w, lp_w, hi, hl, matched) : 1.0f;

                std::unique_lock lock(mtx_);
                if (req.gen != latest_gen_.load(std::memory_order_acquire))
                    continue;
                stop_voice_locked();
                if (!ensure_init_locked())
                    continue;
                intro_ = std::move(in_w);
                loop_ = std::move(lp_w);
                has_intro_ = hi;
                has_loop_ = hl;
                should_loop_ = req.should_loop;
                gapless_ = req.gapless && !matched;
                speed_ = speed;
                // Respect any set_paused() / set_volume() calls that arrived while loading
                const WAVEFORMATEX& first_fmt = hi ? intro_.fmt : loop_.fmt;
                if (FAILED(xa_->CreateSourceVoice(&voice_, &first_fmt, XAUDIO2_VOICE_USEFILTER)) || !voice_) {
                    stop_voice_locked();
                    continue;
                }
                voice_->SetVolume(vol_);
                voice_->SetFrequencyRatio(speed_);
                apply_place_locked();
                active_gen_ = req.gen;
                if (hi) {
                    XAUDIO2_BUFFER b{};
                    b.AudioBytes = static_cast<UINT32>(intro_.pcm.size());
                    b.pAudioData = intro_.pcm.data();
                    b.Flags = hl ? 0u : XAUDIO2_END_OF_STREAM;
                    if (!hl) set_loop(b, intro_, should_loop_, gapless_);
                    voice_->SubmitSourceBuffer(&b);
                    if (hl) {
                        if (same_fmt(intro_.fmt, loop_.fmt)) {
                            XAUDIO2_BUFFER lb{};
                            lb.AudioBytes = static_cast<UINT32>(loop_.pcm.size());
                            lb.pAudioData = loop_.pcm.data();
                            set_loop(lb, loop_, should_loop_, gapless_);
                            lb.Flags = should_loop_ ? 0u : XAUDIO2_END_OF_STREAM;
                            voice_->SubmitSourceBuffer(&lb);
                        } else {
                            pending_loop_switch_ = true;
                        }
                    }
                } else {
                    XAUDIO2_BUFFER lb{};
                    lb.AudioBytes = static_cast<UINT32>(loop_.pcm.size());
                    lb.pAudioData = loop_.pcm.data();
                    set_loop(lb, loop_, should_loop_, gapless_);
                    lb.Flags = should_loop_ ? 0u : XAUDIO2_END_OF_STREAM;
                    voice_->SubmitSourceBuffer(&lb);
                }
                if (!paused_)
                    voice_->Start(0);
            }
        }
    }

    void ensure_loader_started()
    {
        std::unique_lock lk(req_mtx_);
        if (!req_ev_)
            req_ev_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!loader_thread_ && req_ev_) {
            stop_loader_ = false;
            loader_thread_ = CreateThread(nullptr, 0, &MusicPlayer::loader_proc, this, 0, nullptr);
        }
    }

    bool ensure_init_locked()
    {
        if (xa_ && master_)
            return true;
        if (!dll_) {
            dll_ = LoadLibraryW(L"xaudio2_9.dll");
            if (!dll_)
                dll_ = LoadLibraryW(L"xaudio2_8.dll");
            if (!dll_)
                return false;
        }
        auto fn = reinterpret_cast<XAudio2CreateFn>(GetProcAddress(dll_, "XAudio2Create"));
        if (!fn)
            return false;
        if (FAILED(fn(&xa_, 0, XAUDIO2_DEFAULT_PROCESSOR)) || !xa_)
            return false;
        if (FAILED(xa_->CreateMasteringVoice(&master_)) || !master_) {
            xa_->Release();
            xa_ = nullptr;
            return false;
        }
        return true;
    }

    void apply_place_locked()
    {
        if (!voice_ || !master_)
            return;
        XAUDIO2_VOICE_DETAILS in{}, out{};
        voice_->GetVoiceDetails(&in);
        master_->GetVoiceDetails(&out);
        // Mono and stereo music on anything with a front left and right; the rest keeps XAudio2's own mix
        if (in.InputChannels <= 2 && out.InputChannels >= 2 && out.InputChannels <= XAUDIO2_MAX_AUDIO_CHANNELS) {
            float m[2 * XAUDIO2_MAX_AUDIO_CHANNELS]{}; // [in + channels_in * out]; out 0 and 1 = front left, right
            if (in.InputChannels == 1) {
                m[0] = place_.left;
                m[1] = place_.right;
            } else {
                const float own = 0.5f + 0.5f * place_.spread;
                const float other = 0.5f - 0.5f * place_.spread;
                m[0] = place_.left * own;
                m[1] = place_.left * other;
                m[2] = place_.right * other;
                m[3] = place_.right * own;
            }
            voice_->SetOutputMatrix(master_, in.InputChannels, out.InputChannels, m);
        }
        XAUDIO2_FILTER_PARAMETERS f{LowPassFilter, 1.0f, 1.0f}; // 1, 1 = no filtering
        const float rate = static_cast<float>(in.InputSampleRate);
        if (rate > 0.0f && place_.cutoff * 6.0f < rate)
            f.Frequency = 2.0f * std::sin(3.14159265f * place_.cutoff / rate);
        voice_->SetFilterParameters(&f);
    }

    void stop_voice_locked()
    {
        if (voice_) {
            voice_->Stop(0);
            voice_->FlushSourceBuffers();
            voice_->DestroyVoice();
            voice_ = nullptr;
        }
        intro_ = {};
        loop_ = {};
        has_intro_ = false;
        has_loop_ = false;
        pending_loop_switch_ = false;
        active_gen_ = 0;
    }

    static bool same_fmt(const WAVEFORMATEX& a, const WAVEFORMATEX& b)
    {
        return a.wFormatTag == b.wFormatTag && a.nChannels == b.nChannels &&
               a.nSamplesPerSec == b.nSamplesPerSec && a.wBitsPerSample == b.wBitsPerSample;
    }

    static void set_loop(XAUDIO2_BUFFER& buffer, const WavData& wav, bool repeat, bool gapless)
    {
        buffer.LoopCount = repeat ? XAUDIO2_LOOP_INFINITE : 0u;
        if (repeat && wav.loop_length) {
            buffer.LoopBegin = wav.loop_begin;
            buffer.LoopLength = wav.loop_length;
        }
        if (repeat && gapless && wav.fmt.wFormatTag == WAVE_FORMAT_PCM && wav.fmt.wBitsPerSample == 16 &&
            wav.fmt.nBlockAlign == wav.fmt.nChannels * sizeof(int16_t) && wav.fmt.nBlockAlign > 0) {
            const auto region = pcm16_loop_region(reinterpret_cast<const int16_t*>(wav.pcm.data()),
                wav.pcm.size() / wav.fmt.nBlockAlign, wav.fmt.nChannels, wav.fmt.nSamplesPerSec);
            // PlayBegin remains zero: the initial cue delay plays once. Repeats skip
            // only recovered near-silent edge padding, with a short guard at either end.
            buffer.LoopBegin = region.begin;
            buffer.LoopLength = region.length;
        }
    }

public:
    bool available()
    {
        std::unique_lock lock(mtx_);
        const bool ok = ensure_init_locked();
        lock.unlock();
        if (ok)
            ensure_loader_started();
        return ok;
    }

    bool play(const std::wstring& intro_path, const std::wstring& loop_path, bool should_loop, float vol, bool start_paused,
              bool gapless = false)
    {
        if (intro_path.empty() && loop_path.empty())
            return false;
        ensure_loader_started();
        const uint64_t gen = latest_gen_.fetch_add(1u, std::memory_order_acq_rel) + 1u;
        {
            std::unique_lock lock(mtx_);
            if (!ensure_init_locked())
                return false;
            if (voice_)
                voice_->Stop(0);
            paused_ = start_paused;
            vol_ = std::fmax(0.0f, std::fmin(2.5f, vol));
            place_ = {};
        }
        {
            std::unique_lock lk(req_mtx_);
            pending_req_ = {gen, intro_path, loop_path, should_loop, gapless};
            has_req_ = true;
            stop_voice_req_ = false;
        }
        if (req_ev_)
            SetEvent(req_ev_);
        return true;
    }

    void stop()
    {
        const uint64_t gen = latest_gen_.fetch_add(1u, std::memory_order_acq_rel) + 1u;
        {
            // Immediate non-blocking silence if uncontended; DestroyVoice runs off-thread in loader_loop()
            std::unique_lock lock(mtx_, std::try_to_lock);
            if (lock.owns_lock()) {
                if (voice_)
                    voice_->Stop(0);
                pending_loop_switch_ = false;
                active_gen_ = 0;
                paused_ = false;
            }
        }
        {
            std::unique_lock lk(req_mtx_);
            has_req_ = false;
            stop_voice_req_ = true;
            stop_gen_ = gen;
        }
        if (req_ev_)
            SetEvent(req_ev_);
    }

    void set_volume(float vol)
    {
        std::unique_lock lock(mtx_);
        vol_ = std::fmax(0.0f, std::fmin(2.5f, vol));
        if (voice_)
            voice_->SetVolume(vol_);
    }

    void set_place(const MusicPlace& p)
    {
        std::unique_lock lock(mtx_);
        place_.left = std::fmax(0.0f, std::fmin(1.0f, p.left));
        place_.right = std::fmax(0.0f, std::fmin(1.0f, p.right));
        place_.spread = std::fmax(0.0f, std::fmin(1.0f, p.spread));
        place_.cutoff = std::fmax(200.0f, std::fmin(20000.0f, p.cutoff));
        apply_place_locked();
    }

    void set_paused(bool p)
    {
        std::unique_lock lock(mtx_);
        if (paused_ == p)
            return;
        paused_ = p;
        if (!voice_)
            return;
        if (p)
            voice_->Stop(0);
        else
            voice_->Start(0);
    }

    void tick()
    {
        std::unique_lock lock(mtx_, std::try_to_lock);
        if (!lock.owns_lock() || !voice_ || !pending_loop_switch_ || paused_)
            return;
        if (active_gen_ != latest_gen_.load(std::memory_order_acquire))
            return;
        XAUDIO2_VOICE_STATE st{};
        voice_->GetState(&st, XAUDIO2_VOICE_NOSAMPLESPLAYED);
        if (st.BuffersQueued == 0) {
            pending_loop_switch_ = false;
            voice_->Stop(0);
            voice_->DestroyVoice();
            voice_ = nullptr;
            if (has_loop_ && SUCCEEDED(xa_->CreateSourceVoice(&voice_, &loop_.fmt, XAUDIO2_VOICE_USEFILTER)) && voice_) {
                voice_->SetVolume(vol_);
                voice_->SetFrequencyRatio(speed_);
                apply_place_locked();
                XAUDIO2_BUFFER lb{};
                lb.AudioBytes = static_cast<UINT32>(loop_.pcm.size());
                lb.pAudioData = loop_.pcm.data();
                set_loop(lb, loop_, should_loop_, gapless_);
                lb.Flags = should_loop_ ? 0u : XAUDIO2_END_OF_STREAM;
                if (FAILED(voice_->SubmitSourceBuffer(&lb))) { stop_voice_locked(); return; }
                if (!paused_)
                    voice_->Start(0);
            }
        }
    }

    void shutdown()
    {
        latest_gen_.fetch_add(1u, std::memory_order_acq_rel);
        {
            std::unique_lock lk(req_mtx_);
            stop_loader_ = true;
            has_req_ = false;
            stop_voice_req_ = false;
        }
        if (req_ev_)
            SetEvent(req_ev_);
        if (loader_thread_) {
            WaitForSingleObject(loader_thread_, 1000);
            CloseHandle(loader_thread_);
            loader_thread_ = nullptr;
        }
        if (req_ev_) {
            CloseHandle(req_ev_);
            req_ev_ = nullptr;
        }
        std::unique_lock lock(mtx_);
        stop_voice_locked();
        if (master_) {
            master_->DestroyVoice();
            master_ = nullptr;
        }
        if (xa_) {
            xa_->Release();
            xa_ = nullptr;
        }
        if (dll_) {
            FreeLibrary(dll_);
            dll_ = nullptr;
        }
    }
};

MusicPlayer g_music;

Plugin g;

double now_s()
{
    static LARGE_INTEGER freq = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) / static_cast<double>(freq.QuadPart);
}

double anim_now_s()
{
    if (g.paused.load(std::memory_order_acquire))
        return g.pause_start.load(std::memory_order_relaxed) - g.pause_accum.load(std::memory_order_relaxed);
    return now_s() - g.pause_accum.load(std::memory_order_acquire);
}

void plog(vise_log_level_t lvl, const char* fmt, ...);

void set_game_paused(bool want, uint32_t reason_bits = 0)
{
    std::unique_lock lock(g.pause_mtx);
    const bool cur = g.paused.load(std::memory_order_relaxed);
    if (cur == want)
        return;
    const double t = now_s();
    if (want) {
        g.pause_start.store(t, std::memory_order_relaxed);
        g.last_pause_flags.store(reason_bits, std::memory_order_relaxed);
        g.paused.store(true, std::memory_order_release);
        g_music.set_paused(true);
    } else {
        const double dt = std::fmax(0.0, t - g.pause_start.load(std::memory_order_relaxed));
        g.pause_accum.store(g.pause_accum.load(std::memory_order_relaxed) + dt, std::memory_order_release);
        g.paused.store(false, std::memory_order_release);
        g_music.set_paused(false);
        g.last_resume_dt.store(dt, std::memory_order_release);
    }
}

void update_effective_pause(uint32_t reason_bits = 0)
{
    const bool want = g.luau_paused.load(std::memory_order_acquire) || g.engine_paused.load(std::memory_order_acquire);
    set_game_paused(want, reason_bits);
}

uint32_t seh_read_engine_pause(uint64_t base, bool timer_ok, bool aud_ok)
{
    __try {
        uint32_t bits = 0;
        if (timer_ok) {
            if (*reinterpret_cast<const volatile uint8_t*>(base + kPauseTimerFlagRva) != 0)
                bits |= 0x1u;
            if (*reinterpret_cast<const volatile uint8_t*>(base + kPauseUserFlagRva) != 0)
                bits |= 0x2u;
            if (*reinterpret_cast<const volatile uint8_t*>(base + kPauseSysFlagRva) != 0)
                bits |= 0x4u;
        }
        if (aud_ok) {
            const uintptr_t aud = *reinterpret_cast<const volatile uintptr_t*>(base + kAudioEnginePtrRva);
            if (aud >= 0x10000u && aud < 0x00007FFFFFFFFFFFull) {
                const uint8_t active = *reinterpret_cast<const volatile uint8_t*>(aud + 0x08u);
                if (active == 1) {
                    const uint32_t mask = *reinterpret_cast<const volatile uint32_t*>(aud + 0x0Cu);
                    if ((mask & 0x0Cu) != 0)
                        bits |= ((mask & 0xFFu) << 8);
                }
            }
        }
        return bits;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

void poll_engine_pause()
{
    if (!g.base || (!g.pause_flags_ready && !g.audio_pause_ready))
        return;
    const uint32_t bits = seh_read_engine_pause(g.base, g.pause_flags_ready, g.audio_pause_ready);
    const bool p = (bits != 0);
    if (p != g.engine_paused.load(std::memory_order_relaxed)) {
        g.engine_paused.store(p, std::memory_order_release);
        update_effective_pause(bits);
    }
}

DWORD WINAPI pause_thread_proc(LPVOID)
{
    while (!g.pause_stop.load(std::memory_order_acquire)) {
        poll_engine_pause();
        if (!g.paused.load(std::memory_order_acquire))
            g_music.tick();
        Sleep(8);
    }
    return 0;
}

bool resolve_script_wav(const std::string& rel, std::wstring& out)
{
    out.clear();
    if (rel.empty() || rel.find("..") != std::string::npos || rel[0] == '/' || rel[0] == '\\' ||
        rel.find(':') != std::string::npos)
        return false;
    std::wstring w(rel.begin(), rel.end());
    for (wchar_t& c : w)
        if (c == L'/')
            c = L'\\';
    out = g.scripts_dir + w;
    return true;
}

void plog(vise_log_level_t lvl, const char* fmt, ...)
{
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    g.host.log(lvl, line);
}

// ---- guarded game memory access (no C++ objects in these functions: SEH) -------------------------

bool is_valid_ptr(const void* p)
{
    const uintptr_t a = reinterpret_cast<uintptr_t>(p);
    return a >= 0x10000u && a < 0x00007FFFFFFFFFFFull;
}

bool is_valid_frame_ptr(const void* p)
{
    const uintptr_t a = reinterpret_cast<uintptr_t>(p);
    return a >= 0x10000u && a < 0x00007FFFFFFFFFFFull && (a & 0xFu) == 0;
}

// Exact hash used by game function 0x144E2AC50 (inside 0x144E2ABB0) to verify that a cached
// rec_holder at owner+0x88 matches (frame_desc->0x28, skel_state->0x1B8).
uint64_t rec_holder_sig(uint64_t frame_desc_sig, uint64_t skel_data_sig)
{
    constexpr uint64_t kMul = 0x9DDFEA08EB382D69ull;
    uint64_t a = (frame_desc_sig + 0x651E95C4D06FBFB1ull) ^ skel_data_sig;
    a *= kMul;
    const uint64_t b = skel_data_sig ^ a;
    a = ((a >> 47) ^ b) * kMul;
    return ((a >> 47) ^ a) * kMul;
}

void* seh_handle_to_entity(HandleToEntityFn* fn, const uint8_t handle[16])
{
    __try {
        return fn ? fn(handle) : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

void* seh_ped_skeleton(PedSkeletonFn* fn, void* ped)
{
    __try {
        return (fn && is_valid_ptr(ped)) ? fn(ped) : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

int seh_bone_index(BoneIndexFn* fn, void* ped, uint32_t tag)
{
    __try {
        return (fn && is_valid_ptr(ped)) ? fn(ped, tag) : -1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

bool seh_entity_to_handle(EntityToHandleFn* fn, void* ped, uint8_t out_handle[16])
{
    __try {
        std::memset(out_handle, 0, 16);
        if (!fn || !is_valid_ptr(ped))
            return false;
        fn(ped, out_handle, 2);
        uint64_t lo = 0, hi = 0;
        std::memcpy(&lo, out_handle, 8);
        std::memcpy(&hi, out_handle + 8, 8);
        return lo != 0 || hi != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

struct alignas(16) GridHit {
    const uint8_t* node;
    float dist_sq;
    uint32_t pad;
};
static_assert(sizeof(GridHit) == 16, "GridHit must be 16 bytes");

int seh_query_ped_grid(uint64_t base, QueryPedGridFn* query_fn, float cx, float cy, float cz, float radius,
                       void** out_peds, float* out_d2, int max_peds)
{
    __try {
        if (!query_fn || max_peds <= 0)
            return 0;
        void* grid = *reinterpret_cast<void* const*>(base + kPedSpatialGridPtrRva);
        if (!is_valid_ptr(grid))
            return 0;
        alignas(16) float center[4] = {cx, cy, cz, 0.0f};
        alignas(16) GridHit hits[1024]{};
        int n = query_fn(grid, center, radius, hits, 1024, 0);
        if (n <= 0)
            return 0;
        if (n > 1024)
            n = 1024;
        int count = 0;
        for (int i = 0; i < n && count < max_peds; ++i) {
            const uint8_t* node = hits[i].node;
            if (!is_valid_ptr(node))
                continue;
            const uint64_t raw = *reinterpret_cast<const uint64_t*>(node - 0x20);
            void* ped = reinterpret_cast<void*>(raw & ~0xFull);
            if (!is_valid_ptr(ped))
                continue;
            out_peds[count] = ped;
            out_d2[count] = hits[i].dist_sq;
            ++count;
        }
        return count;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

int seh_scan_entity_ped_pool(uint64_t base, void* player_ped, void** out_peds, int max_peds)
{
    __try {
        if (!is_valid_ptr(player_ped) || max_peds <= 0)
            return 0;
        const uint32_t player_id = *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(player_ped) + 0x9C);
        const uint32_t player_slot = player_id & 0x1FFFFu;
        const uint32_t pool_idx = (player_id >> 17) & 0x1Fu;
        const uint8_t* const* pools = reinterpret_cast<const uint8_t* const*>(base + kEntityPoolsRva);
        const uint8_t* pool = pools[pool_idx];
        if (!is_valid_ptr(pool))
            return 0;
        const uint8_t* storage = *reinterpret_cast<const uint8_t* const*>(pool + 0x00);
        const uint32_t elem_size = *reinterpret_cast<const uint32_t*>(pool + 0x08);
        const uint32_t cap = *reinterpret_cast<const uint32_t*>(pool + 0x0C);
        const uint32_t* flags = *reinterpret_cast<const uint32_t* const*>(pool + 0x28);
        const uint32_t alive_mask = *reinterpret_cast<const uint32_t*>(pool + 0x30);
        if (!is_valid_ptr(storage) || !is_valid_ptr(flags) || elem_size < 0x100u || elem_size > 65536u || cap == 0 ||
            cap > 4096u || player_slot >= cap)
            return 0;
        // Exact self-verification: player_ped must match storage[player_slot]
        if (storage + static_cast<size_t>(player_slot) * elem_size != static_cast<const uint8_t*>(player_ped))
            return 0;
        int count = 0;
        for (uint32_t i = 0; i < cap && count < max_peds; ++i) {
            const uint32_t fl = flags[i];
            if ((fl & alive_mask) != alive_mask)
                continue;
            const uint8_t* ped = storage + static_cast<size_t>(i) * elem_size;
            const uint32_t eid = *reinterpret_cast<const uint32_t*>(ped + 0x9C);
            if ((eid & 0x1FFFFu) != i || ((eid >> 17) & 0x1Fu) != pool_idx)
                continue;
            if ((eid >> 22) != ((fl >> 17) & 0x3FFu))
                continue;
            out_peds[count++] = const_cast<uint8_t*>(ped);
        }
        return count;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

bool seh_fast_pose_extract(const void* job, void** out_state, float** out_frame, uint8_t** out_records, int* out_fast_n)
{
    __try {
        const auto* j = static_cast<const uint8_t*>(job);
        if (!is_valid_ptr(j))
            return false;
        float* frame = *reinterpret_cast<float* const*>(j + 0x28);
        void* state = *reinterpret_cast<void* const*>(j + 0x30);
        uint8_t* records = *reinterpret_cast<uint8_t* const*>(j + 0x38);
        if (!is_valid_frame_ptr(frame) || !is_valid_ptr(state) || !is_valid_ptr(records))
            return false;
        const int fast_n = *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(state) + 0x1D4);
        if (fast_n <= 0 || fast_n > kMaxBones)
            return false;
        *out_state = state;
        *out_frame = frame;
        *out_records = records;
        *out_fast_n = fast_n;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

int seh_bone_count(const uint8_t* state)
{
    __try {
        if (!is_valid_ptr(state))
            return -1;
        const uint32_t groups = *reinterpret_cast<const uint32_t*>(state + 0x14);
        if (groups == 0 || groups > 64)
            return -1;
        int n = 0;
        for (uint32_t gi = 0; gi < groups; ++gi) {
            const uint8_t* grp = *reinterpret_cast<uint8_t* const*>(state + 0x18 + 8 * gi);
            if (!is_valid_ptr(grp))
                return -1;
            n += *reinterpret_cast<const uint16_t*>(grp + 0x6C);
        }
        return n;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -2;
    }
}

// Reads eval_pose's slot table (*state + posed*0x60 + 0x30) so we never touch unposed LOD bones.
bool seh_bone_posed_mask(const uint8_t* state, int n, uint8_t* out_mask)
{
    __try {
        if (!is_valid_ptr(state) || n <= 0)
            return false;
        const uint8_t* base = *reinterpret_cast<uint8_t* const*>(state);
        if (!is_valid_ptr(base))
            return false;
        const uint32_t posed = *reinterpret_cast<const uint32_t*>(state + 0x1D8);
        if (posed == 0 || posed > static_cast<uint32_t>(kMaxBones))
            return false;
        const auto* slots = reinterpret_cast<const int16_t*>(base + static_cast<size_t>(posed) * 0x60u + 0x30u);
        for (int b = 0; b < n; ++b)
            out_mask[b] = (slots[b] != -1) ? 1u : 0u;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// bind pose: per bone, rotation (float4) at +0x00 and position at +0x10 of a 0x50-byte record
bool seh_read_bind(const uint8_t* state, int n, float* rot4, float* pos3, float* scl4, int* parent, ParentOfFn* parent_of)
{
    __try {
        const uint32_t groups = *reinterpret_cast<const uint32_t*>(state + 0x14);
        int b = 0;
        for (uint32_t gi = 0; gi < groups; ++gi) {
            const uint8_t* grp = *reinterpret_cast<uint8_t* const*>(state + 0x18 + 8 * gi);
            if (!is_valid_ptr(grp))
                return false;
            const int cnt = *reinterpret_cast<const uint16_t*>(grp + 0x6C);
            const uint8_t* def = *reinterpret_cast<uint8_t* const*>(grp + 0x28);
            if (cnt > 0 && !is_valid_ptr(def))
                return false;
            for (int i = 0; i < cnt && b < n; ++i, ++b) {
                const float* r = reinterpret_cast<const float*>(def + 0x50 * i);
                std::memcpy(rot4 + 4 * b, r, 16);
                std::memcpy(pos3 + 3 * b, r + 4, 12);
                if (scl4)
                    std::memcpy(scl4 + 4 * b, r + 8, 16);
            }
        }
        for (int i = 0; i < n; ++i)
            parent[i] = parent_of(const_cast<uint8_t*>(state), i);
        return b == n;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// u16 rotation / position channel indices of the bones; returns false on a fault
bool seh_read_records(const uint8_t* records, int n, const int* bones, int count, int which, int* out)
{
    __try {
        for (int i = 0; i < count; ++i) {
            const int b = bones[i];
            out[i] = (b >= 0 && b < n) ? *reinterpret_cast<const uint16_t*>(records + 12 * b + which) : 0xFFFF;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// how many bones of the skeleton read each of `idx` (channel offset `which`: 0 = pos, 2 = rot)
bool seh_count_channel_readers(const uint8_t* records, int n, int which, const int* idx, int count, int* readers)
{
    __try {
        for (int i = 0; i < count; ++i)
            readers[i] = 0;
        for (int b = 0; b < n; ++b) {
            const int r = *reinterpret_cast<const uint16_t*>(records + 12 * b + which) & 0x7FFF;
            for (int i = 0; i < count; ++i)
                if (idx[i] == r)
                    ++readers[i];
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool seh_read_channel(const float* frame, int idx, size_t frame_bytes, const float* bind, float* out, int n)
{
    __try {
        if (!is_valid_frame_ptr(frame) || idx < 0 || (idx & 3) != 0 || idx >= 0x7FFC)
            return false;
        if (frame_bytes > 0 && (static_cast<size_t>(idx) + 4u) * 4u > frame_bytes)
            return false;
        const float* ch = frame + idx;
        uint32_t bits[4];
        std::memcpy(bits, ch, 16);
        const bool use_default = (bits[0] & bits[1] & bits[2] & bits[3]) == 0xFFFFFFFFu;
        const float* src = use_default ? bind : ch;
        for (int k = 0; k < n; ++k)
            out[k] = src[k];
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool seh_job_extract(const void* job, uint64_t base, PassKind pass, void** out_state, float** out_frame,
                     uint8_t** out_records, int* out_rec_count, size_t* out_frame_bytes,
                     bool* out_d2_4, bool* out_sig_miss, void** out_solver = nullptr)
{
    __try {
        if (out_d2_4)
            *out_d2_4 = false;
        if (out_sig_miss)
            *out_sig_miss = false;
        if (out_solver)
            *out_solver = nullptr;
        const auto* j = static_cast<const uint8_t*>(job);
        if (!is_valid_ptr(j))
            return false;
        if (pass == kPassCloth && out_solver) {
            void* sv = *reinterpret_cast<void* const*>(j + 0x40);
            if (is_valid_ptr(sv))
                *out_solver = sv;
        }
        float* frame = *reinterpret_cast<float* const*>(j + 0x28);
        if (!is_valid_frame_ptr(frame))
            return false;
        const size_t owner_off = (pass == kPassCloth) ? 0x38u : 0x30u;
        const uint8_t* owner = *reinterpret_cast<const uint8_t* const*>(j + owner_off);
        if (!is_valid_ptr(owner))
            return false;
        const uint8_t* frame_desc = nullptr;
        size_t frame_bytes = 0;
        if (pass == kPassCloth) {
            if (out_d2_4 && owner[0xD2] == 4u)
                *out_d2_4 = true;
            frame_desc = *reinterpret_cast<const uint8_t* const*>(j + 0x30);
            if (!is_valid_ptr(frame_desc))
                return false;
            frame_bytes = *reinterpret_cast<const uint32_t*>(frame_desc + 0x34);
        } else {
            frame_desc = owner + 8;
            frame_bytes = *reinterpret_cast<const uint16_t*>(frame_desc + 0x34);
        }
        if (frame_bytes < 16u || frame_bytes > 0x100000u)
            return false;
        const uint8_t* comp_container = *reinterpret_cast<const uint8_t* const*>(owner + 0x98);
        if (!is_valid_ptr(comp_container))
            return false;
        const uint8_t skel_comp_id = *reinterpret_cast<const uint8_t*>(base + kSkelCompIdxRva);
        const uint8_t slot_idx = comp_container[0xC0 + skel_comp_id];
        if (slot_idx == 0xFFu)
            return false;
        const uint8_t* skel_comp =
            *reinterpret_cast<const uint8_t* const*>(comp_container + 0x10 + static_cast<size_t>(slot_idx) * 8);
        if (!is_valid_ptr(skel_comp))
            return false;
        void* state = *reinterpret_cast<void* const*>(skel_comp + 0x60);
        if (!is_valid_ptr(state))
            return false;
        *out_state = state;
        const uint8_t* rec_holder = *reinterpret_cast<const uint8_t* const*>(owner + 0x88);
        if (!is_valid_ptr(rec_holder))
            return false;
        // Verify cached rec_holder matches THIS exact frame_desc and skeleton state (as in 0x144E2ABB0).
        // If stale (e.g. LOD/frame_desc changed before the job updated owner+0x88), skip safely.
        const uint64_t f_sig = *reinterpret_cast<const uint64_t*>(frame_desc + 0x28);
        const uint64_t s_sig = *reinterpret_cast<const uint64_t*>(static_cast<const uint8_t*>(state) + 0x1B8);
        const uint64_t expected = rec_holder_sig(f_sig, s_sig);
        if (*reinterpret_cast<const uint64_t*>(rec_holder) != expected) {
            if (out_sig_miss)
                *out_sig_miss = true;
            return false;
        }
        const uint32_t rec_bytes = *reinterpret_cast<const uint32_t*>(rec_holder + 0x18);
        const int rec_count = static_cast<int>(rec_bytes / 12u);
        if (rec_count <= 0 || rec_count > kMaxBones)
            return false;
        *out_frame = frame;
        *out_records = const_cast<uint8_t*>(rec_holder + 0x20);
        *out_rec_count = rec_count;
        *out_frame_bytes = frame_bytes;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool seh_solver_reset_begin(void* solver, bool* out_had_bit)
{
    __try {
        if (out_had_bit)
            *out_had_bit = false;
        auto* s = static_cast<uint8_t*>(solver);
        if (!is_valid_ptr(s))
            return false;
        // Verified at 0x048B0631 / 0x0429CDBA / 0x042A59DF / 0x02B9FBC0:
        // [s+0x60] is the expression/cloth stream; [s+0x207] bit 0x10 triggers GTA VI's built-in
        // reset of all cloth/jiggle/spring solvers (0x90/0xC0/0xD0/0x128) to the current pose.
        if (!is_valid_ptr(*reinterpret_cast<void* const*>(s + 0x60)))
            return false;
        const uint8_t cur = s[0x207];
        if (out_had_bit)
            *out_had_bit = (cur & 0x10u) != 0;
        s[0x207] = static_cast<uint8_t>(cur | 0x10u);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void seh_solver_reset_end(void* solver, bool had_bit)
{
    if (had_bit)
        return;
    __try {
        auto* s = static_cast<uint8_t*>(solver);
        if (is_valid_ptr(s))
            s[0x207] = static_cast<uint8_t>(s[0x207] & ~0x10u);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

bool seh_read_raw16(const float* frame, int idx, size_t frame_bytes, uint32_t out[4])
{
    __try {
        if (!is_valid_frame_ptr(frame) || idx < 0 || (idx & 3) != 0 || idx >= 0x7FFC)
            return false;
        if (frame_bytes > 0 && (static_cast<size_t>(idx) + 4u) * 4u > frame_bytes)
            return false;
        std::memcpy(out, frame + idx, 16);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool seh_blend_channel(float* frame, int idx, size_t frame_bytes, const float* bind, const float* ours, float w, int n,
                       uint32_t* out_written_bits = nullptr)
{
    __try {
        if (!is_valid_frame_ptr(frame) || idx < 0 || (idx & 3) != 0 || idx >= 0x7FFC)
            return false;
        if (frame_bytes > 0 && (static_cast<size_t>(idx) + 4u) * 4u > frame_bytes)
            return false;
        float* ch = frame + idx;
        uint32_t bits[4];
        std::memcpy(bits, ch, 16);
        const bool use_default = (bits[0] & bits[1] & bits[2] & bits[3]) == 0xFFFFFFFFu;
        float orig[4];
        std::memcpy(orig, use_default ? bind : ch, 16);
        if (n == 4) {
            const Q bq{bind[0], bind[1], bind[2], bind[3]};
            Q target{ours[0], ours[1], ours[2], ours[3]};
            if (qdot(target, bq) < 0.0f)
                target = {-target.x, -target.y, -target.z, -target.w};
            Q q;
            if (w >= 0.999f) {
                q = target;
            } else {
                q = slerp(Q{orig[0], orig[1], orig[2], orig[3]}, target, w);
                if (qdot(q, bq) < 0.0f)
                    q = {-q.x, -q.y, -q.z, -q.w};
            }
            ch[0] = q.x;
            ch[1] = q.y;
            ch[2] = q.z;
            ch[3] = q.w;
        } else {
            for (int k = 0; k < 3; ++k)
                ch[k] = orig[k] + (ours[k] - orig[k]) * w;
            if (use_default)
                ch[3] = bind[3];
        }
        if (out_written_bits)
            std::memcpy(out_written_bits, ch, 16);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ---- pose thread ---------------------------------------------------------------------------------

bool prepare(Active& a, const float* frame, const uint8_t* records, int fast_n)
{
    const auto* st = static_cast<const uint8_t*>(a.state);
    const int n = seh_bone_count(st);
    if (n <= 0 || n > kMaxBones) {
        a.note = "could not read the skeleton (bone count " + std::to_string(n) + ")";
        return false;
    }
    std::vector<float> rot(4 * n), pos(3 * n), scl(4 * n);
    std::vector<int> parent(n);
    if (!seh_read_bind(st, n, rot.data(), pos.data(), scl.data(), parent.data(), g.parent_of)) {
        a.note = "could not read the bind pose";
        return false;
    }
    a.skel.parent = parent;
    a.skel.bind_rot.resize(n);
    a.skel.bind_pos.resize(n);
    a.bind_scale.resize(n);
    for (int b = 0; b < n; ++b) {
        a.skel.bind_rot[b] = {rot[4 * b], rot[4 * b + 1], rot[4 * b + 2], rot[4 * b + 3]};
        a.skel.bind_pos[b] = {pos[3 * b], pos[3 * b + 1], pos[3 * b + 2]};
        a.bind_scale[b] = {scl[4 * b], scl[4 * b + 1], scl[4 * b + 2], scl[4 * b + 3]};
        if (parent[b] >= b) {
            a.note = "bone " + std::to_string(b) + " comes before its parent " + std::to_string(parent[b]);
            return false;
        }
    }
    a.skel.entry_bone = a.entry_bone;
    for (int& b : a.skel.entry_bone)
        if (b >= n)
            b = -1;
    a.rt.keep_game_palm = g.finger_game_palm.load(std::memory_order_relaxed);
    if (!a.rt.prepare(*a.clip, a.skel)) {
        a.note = a.rt.note;
        return false;
    }

    // Choose the best body-position bone(s) with a dedicated non-shared position track:
    // prefer SKEL_ROOT (common ancestor of Pelvis & Spine_Root, matching RAGE animations),
    // falling back to offset_bones (Pelvis / Spine_Root).
    auto has_dedicated_pos = [&](int b) -> bool {
        if (b < 0 || b >= n || !records)
            return false;
        int pidx = 0;
        if (!seh_read_records(records, n, &b, 1, 0, &pidx) || (pidx & 0x8000))
            return false;
        const int masked = pidx & 0x7FFF;
        int readers = 0;
        return seh_count_channel_readers(records, n, 0, &masked, 1, &readers) && readers == 1;
    };
    auto is_common_ancestor = [&](int cand) -> bool {
        if (cand < 0 || cand >= n)
            return false;
        for (int ob : a.rt.offset_bones)
            if (ob != cand && !a.rt.is_ancestor(a.skel, cand, ob))
                return false;
        return true;
    };

    std::vector<int> chosen_pos;
    if (a.skel_root_bone >= 0 && is_common_ancestor(a.skel_root_bone) && has_dedicated_pos(a.skel_root_bone)) {
        chosen_pos.push_back(a.skel_root_bone);
    } else {
        for (int anc = a.rt.root_bone; anc >= 0; anc = a.skel.parent[anc]) {
            if (is_common_ancestor(anc) && has_dedicated_pos(anc)) {
                chosen_pos.push_back(anc);
                break;
            }
        }
    }
    if (chosen_pos.empty()) {
        for (int ob : a.rt.offset_bones)
            if (has_dedicated_pos(ob))
                chosen_pos.push_back(ob);
    }

    // Read the ped's unmodified standing idle pose on body_chain + chosen_pos so facing direction
    // (live_basis) and foot grounding align with GTA VI's live standing idle.
    std::vector<Q> live_lrot = a.skel.bind_rot;
    std::vector<V3> live_lpos = a.skel.bind_pos;
    std::vector<uint8_t> got_rot(n, 0);
    if (is_valid_frame_ptr(frame) && is_valid_ptr(records)) {
        std::vector<uint8_t> pm(n, 1);
        if (fast_n > 0) {
            for (int b = 0; b < n; ++b)
                pm[b] = (b < fast_n) ? 1u : 0u;
        } else {
            seh_bone_posed_mask(st, n, pm.data());
        }
        const int rec_lim = (fast_n > 0 && fast_n < n) ? fast_n : n;
        std::vector<int> to_read = a.rt.body_chain;
        for (int b : chosen_pos)
            to_read.push_back(b);
        for (int b : to_read) {
            if (b < 0 || b >= rec_lim || !pm[b])
                continue;
            int ridx = 0, pidx = 0;
            if (seh_read_records(records, rec_lim, &b, 1, 2, &ridx) && !(ridx & 0x8000)) {
                const Q& bq = a.skel.bind_rot[b];
                const float bind[4] = {bq.x, bq.y, bq.z, bq.w};
                float out[4]{};
                if (seh_read_channel(frame, ridx & 0x7FFF, 0, bind, out, 4)) {
                    live_lrot[b] = qnorm(Q{out[0], out[1], out[2], out[3]});
                    got_rot[b] = 1u;
                }
            }
            if (seh_read_records(records, rec_lim, &b, 1, 0, &pidx) && !(pidx & 0x8000)) {
                const V3& bp = a.skel.bind_pos[b];
                const float bind[4] = {bp.x, bp.y, bp.z, 0.0f};
                float out[3]{};
                if (seh_read_channel(frame, pidx & 0x7FFF, 0, bind, out, 3))
                    live_lpos[b] = {out[0], out[1], out[2]};
            }
        }
    }
    bool legs_complete = true;
    for (int idx_leg : {0, 1, 2, 4, 5, 6}) {
        const int lb = a.rt.leg_bones[idx_leg];
        if (lb >= 0 && lb < n && !got_rot[lb])
            legs_complete = false;
    }
    a.live_lrot = std::move(live_lrot);
    a.live_lpos = std::move(live_lpos);
    a.chosen_pos = std::move(chosen_pos);
    a.live_legs_complete = legs_complete;
    a.rt.configure_grounding(*a.clip, a.skel, a.chosen_pos, a.live_lrot, a.live_lpos, a.live_legs_complete, !a.fixed_facing);

    // Collect unwritten shoulder/arm helper subtrees strictly under the 8 arm bones
    // (Clavicles, UpperArms, Forearms, Hands). Skipping `in_write[b]` keeps all 67 posed SKEL_*
    // bones untouched, and excluding chest keeps torso/hem cloth simulation 100% live.
    a.arm_helpers.clear();
    {
        auto is_arm_anchor = [&](int p) -> bool {
            if (p < 0)
                return false;
            for (int s = 0; s < 2; ++s) {
                if (p == a.rt.arm_clav[s] || p == a.rt.arm_bones[s][0] || p == a.rt.arm_bones[s][1] || p == a.rt.arm_bones[s][2])
                    return true;
            }
            return false;
        };
        std::vector<uint8_t> in_arm_hlp(n, 0);
        for (int b = 0; b < n; ++b) {
            if (a.rt.in_write[b])
                continue;
            const int p = a.skel.parent[b];
            if (is_arm_anchor(p) || (p >= 0 && in_arm_hlp[p])) {
                in_arm_hlp[b] = 1u;
                a.arm_helpers.push_back(b);
            }
        }
    }

    char buf[512];
    int len = std::snprintf(buf, sizeof(buf),
                  "%s: skel %d, %d clip bones, %zu write, pos %d (live=%d, lbasis=%d, leg=%.2fm, scale=%.2f, bias=%+.3fm), basis (%.2f %.2f %.2f %.2f) [bind %.2f %.2f %.2f %.2f]",
                  a.clip_name.c_str(), n, a.rt.mapped, a.rt.write.size(),
                  a.chosen_pos.empty() ? -1 : a.chosen_pos[0], a.rt.used_live_idle ? 1 : 0, a.rt.used_live_basis ? 1 : 0,
                  a.rt.leg_length, a.rt.scale, a.rt.ground_bias,
                  a.rt.basis.x, a.rt.basis.y, a.rt.basis.z, a.rt.basis.w,
                  a.rt.bind_basis.x, a.rt.bind_basis.y, a.rt.bind_basis.z, a.rt.bind_basis.w);
    if (a.clip->version >= 3 && len > 0 && len < static_cast<int>(sizeof(buf)))
        len += std::snprintf(buf + len, sizeof(buf) - len, ", axes: %d same, %d flip, %d turn%s%s",
                             a.rt.axes_same, a.rt.axes_flipped, a.rt.axes_turned,
                             a.rt.turned_detail.empty() ? "" : " >20d:", a.rt.turned_detail.c_str());
    if (a.clip->version >= 3 && len > 0 && len < static_cast<int>(sizeof(buf))) {
        std::snprintf(buf + len, sizeof(buf) - len, ", fa_tw=(%+.1fd,%+.1fd), fingers %d, v%u rest %d palm %d",
                      a.rt.arm_fa_rest_twist[0] * 57.29578f, a.rt.arm_fa_rest_twist[1] * 57.29578f, a.rt.finger_fixed,
                      a.clip->version, a.rt.rest_turned, a.rt.rest_palm);
    }
    a.note = buf;
    return true;
}

// Instant zero-latency preparation when switching clips on an already-calibrated skeleton.
// Preserves the ped's standing idle grounding/facing so stand<->walk transitions have zero
// height jump and zero 1-frame cloth/expression pop.
bool prepare_from_cached(Active& a, const Active& old)
{
    const int n = static_cast<int>(old.skel.parent.size());
    if (n <= 0 || n > kMaxBones || old.live_lrot.size() != static_cast<size_t>(n) ||
        old.live_lpos.size() != static_cast<size_t>(n))
        return false;
    a.skel.parent = old.skel.parent;
    a.skel.bind_rot = old.skel.bind_rot;
    a.skel.bind_pos = old.skel.bind_pos;
    a.skel.entry_bone = a.entry_bone;
    for (int& b : a.skel.entry_bone)
        if (b >= n)
            b = -1;
    a.rt.keep_game_palm = g.finger_game_palm.load(std::memory_order_relaxed);
    if (!a.rt.prepare(*a.clip, a.skel)) {
        a.note = a.rt.note;
        return false;
    }
    a.live_lrot = old.live_lrot;
    a.live_lpos = old.live_lpos;
    a.chosen_pos = old.chosen_pos;
    a.live_legs_complete = old.live_legs_complete;
    a.rt.configure_grounding(*a.clip, a.skel, a.chosen_pos, a.live_lrot, a.live_lpos, a.live_legs_complete, !a.fixed_facing);
    a.arm_helpers = old.arm_helpers;
    a.bind_scale = old.bind_scale;
    a.hlp_cached_records = old.hlp_cached_records;
    a.hlp_cached_rec_n = old.hlp_cached_rec_n;
    a.hlp_rot_idx = old.hlp_rot_idx;
    a.hlp_pos_idx = old.hlp_pos_idx;
    a.hlp_scl_idx = old.hlp_scl_idx;

    char buf[512];
    int len = std::snprintf(buf, sizeof(buf),
                  "%s: skel %d, %d clip bones, %zu write, pos %d (cached, live=%d, lbasis=%d, leg=%.2fm, scale=%.2f, bias=%+.3fm), basis (%.2f %.2f %.2f %.2f)",
                  a.clip_name.c_str(), n, a.rt.mapped, a.rt.write.size(),
                  a.chosen_pos.empty() ? -1 : a.chosen_pos[0], a.rt.used_live_idle ? 1 : 0, a.rt.used_live_basis ? 1 : 0,
                  a.rt.leg_length, a.rt.scale, a.rt.ground_bias,
                  a.rt.basis.x, a.rt.basis.y, a.rt.basis.z, a.rt.basis.w);
    if (a.clip->version >= 3 && len > 0 && len < static_cast<int>(sizeof(buf)))
        len += std::snprintf(buf + len, sizeof(buf) - len, ", axes: %d same, %d flip, %d turn%s%s",
                             a.rt.axes_same, a.rt.axes_flipped, a.rt.axes_turned,
                             a.rt.turned_detail.empty() ? "" : " >20d:", a.rt.turned_detail.c_str());
    if (a.clip->version >= 3 && len > 0 && len < static_cast<int>(sizeof(buf)))
        std::snprintf(buf + len, sizeof(buf) - len, ", fa_tw=(%+.1fd,%+.1fd), fingers %d, v%u rest %d palm %d",
                      a.rt.arm_fa_rest_twist[0] * 57.29578f, a.rt.arm_fa_rest_twist[1] * 57.29578f, a.rt.finger_fixed,
                      a.clip->version, a.rt.rest_turned, a.rt.rest_palm);
    a.note = buf;
    return true;
}

void prepare_guarded(Active* a, void* state, const float* frame, const uint8_t* records, int fast_n)
{
    if (!a || a->state != state || a->prep.load(std::memory_order_acquire) != 0)
        return;
    a->in_use.fetch_add(1, std::memory_order_acq_rel);
    {
        std::unique_lock lock(a->mtx);
        if (a->prep.load(std::memory_order_relaxed) == 0)
            a->prep.store(prepare(*a, frame, records, fast_n) ? 1 : -1, std::memory_order_release);
    }
    a->in_use.fetch_sub(1, std::memory_order_acq_rel);
}

float compute_weight(const Active& a, double now)
{
    const float elapsed = static_cast<float>(now - a.t_created);
    float w = std::fmin(1.0f, std::fmax(0.0f, elapsed) / a.blend_in);
    w = w * w * (3.0f - 2.0f * w); // 1.0.56: eased in and out (a linear ramp starts and ends with a visible kink)
    const double ts = a.t_stop.load(std::memory_order_acquire);
    if (ts > 0)
        w *= std::fmin(1.0f, std::fmax(0.0f, 1.0f - static_cast<float>(now - ts) / kBlendOut));
    return w;
}

void bump_pass_counter(Active& a, PassKind pass)
{
    if (pass == kPassCloth)
        a.cloth_calls.fetch_add(1, std::memory_order_relaxed);
    else if (pass == kPassExpr)
        a.expr_calls.fetch_add(1, std::memory_order_relaxed);
    else
        a.calls.fetch_add(1, std::memory_order_relaxed);
}

// [arms] in <game>/plugins/vi-emotes-pose.ini. Missing file/keys = v1.2.1 defaults (v1.1.1 arm look,
// Re-read on player `play` only when vi-emotes-pose.ini mtime actually changed (zero disk I/O stutter).
void load_arm_config()
{
    if (g.ini_path.empty())
        return;
    const wchar_t* f = g.ini_path.c_str();
    static bool s_loaded = false;
    static uint64_t s_last_mtime = 0;
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    uint64_t mtime = 0;
    if (GetFileAttributesExW(f, GetFileExInfoStandard, &fad)) {
        mtime = (static_cast<uint64_t>(fad.ftLastWriteTime.dwHighDateTime) << 32) | fad.ftLastWriteTime.dwLowDateTime;
    }
    if (s_loaded && mtime == s_last_mtime)
        return;
    s_loaded = true;
    s_last_mtime = mtime;
    auto get_f = [&](const wchar_t* key, float def, float lo, float hi) {
        wchar_t buf[64]{};
        GetPrivateProfileStringW(L"arms", key, L"", buf, 64, f);
        if (!buf[0])
            return def;
        const float v = static_cast<float>(_wtof(buf));
        return std::fmax(lo, std::fmin(hi, v));
    };
    const bool hinge = GetPrivateProfileIntW(L"arms", L"elbow_hinge", 0, f) != 0;
    const bool clamp = GetPrivateProfileIntW(L"arms", L"clavicle_clamp", 0, f) != 0;
    const int mode = std::clamp(static_cast<int>(GetPrivateProfileIntW(L"arms", L"helper_reset", 1, f)), 0, 2);
    const float mdeg = get_f(L"helper_max_deg", 75.0f, 10.0f, 180.0f);
    const float mmm = get_f(L"helper_max_mm", 80.0f, 5.0f, 500.0f);
    const bool ldiff = GetPrivateProfileIntW(L"debug", L"loop_diff", 0, f) != 0;
    const bool palm = GetPrivateProfileIntW(L"fingers", L"game_palm", 1, f) != 0;
    g.finger_game_palm.store(palm, std::memory_order_relaxed);
    g.arm_elbow_hinge.store(hinge, std::memory_order_relaxed);
    g.arm_clav_clamp.store(clamp, std::memory_order_relaxed);
    g.arm_helper_mode.store(mode, std::memory_order_relaxed);
    g.arm_helper_max_deg.store(mdeg, std::memory_order_relaxed);
    g.arm_helper_max_mm.store(mmm, std::memory_order_relaxed);
    g.diag_loop_diff.store(ldiff, std::memory_order_relaxed);
    char buf[192];
    std::snprintf(buf, sizeof(buf), "elbow_hinge=%d clavicle_clamp=%d helper_reset=%d (%s) max=%.0fd/%.0fmm, fingers game_palm=%d",
                  hinge ? 1 : 0, clamp ? 1 : 0, mode, mode == 0 ? "live" : (mode == 1 ? "guard" : "full"), mdeg, mmm, palm ? 1 : 0);
    if (g.arm_cfg_logged != buf) {
        g.arm_cfg_logged = buf;
        plog(VISE_LOG_INFO, "vi-emotes-pose: arms: %s", buf);
    }
}

void reset_arm_helpers(Active& a, float* frame, const uint8_t* records, int rec_n, size_t frame_bytes, float w, bool record_stats)
{
    const int mode = g.arm_helper_mode.load(std::memory_order_relaxed);
    if (mode <= 0 || a.arm_helpers.empty() || !is_valid_frame_ptr(frame) || !is_valid_ptr(records) || w <= 1e-4f)
        return;
    const bool guard = (mode == 1);
    const float max_deg = g.arm_helper_max_deg.load(std::memory_order_relaxed);
    const float max_m = g.arm_helper_max_mm.load(std::memory_order_relaxed) * 0.001f;
    // Guard mode: while the emote is blending (start from idle, emote-to-emote switch, stop) the arm
    // helpers still carry GTA VI's idle state (crossed arms) and lagging muscle/sleeve springs, so pin
    // them to bind exactly like v1.2; once at full weight (solver reset fires there) ease them back to
    // live over kHelperFadeIn so corrective deltoid/bicep/forearm-twist shapes return without a pop.
    float fw = 0.0f;
    if (guard) {
        const double now = anim_now_s();
        const bool stopping = a.t_stop.load(std::memory_order_relaxed) > 0.0;
        if (!stopping && compute_weight(a, now) < 0.999f) {
            a.hlp_live_t = -1.0;
            fw = 1.0f;
        } else if (a.hlp_live_t < 0.0) {
            if (!stopping)
                a.hlp_live_t = now;
            fw = 1.0f;
        } else {
            const float u = std::fmin(1.0f, std::fmax(0.0f, static_cast<float>(now - a.hlp_live_t) / kHelperFadeIn));
            fw = 1.0f - u * u * (3.0f - 2.0f * u);
        }
    }
    const size_t nh = a.arm_helpers.size();
    if (a.hlp_cached_records != records || a.hlp_cached_rec_n != rec_n || a.hlp_rot_idx.size() != nh) {
        a.hlp_cached_records = records;
        a.hlp_cached_rec_n = rec_n;
        a.hlp_rot_idx.assign(nh, -1);
        a.hlp_pos_idx.assign(nh, -1);
        a.hlp_scl_idx.assign(nh, -1);
        std::vector<int> raw_r(nh, 0xFFFF), raw_p(nh, 0xFFFF), raw_s(nh, 0xFFFF);
        std::vector<int> m_r(nh, 0), m_p(nh, 0), m_s(nh, 0), cnt_r(nh, 0), cnt_p(nh, 0), cnt_s(nh, 0);
        if (seh_read_records(records, rec_n, a.arm_helpers.data(), static_cast<int>(nh), 2, raw_r.data()) &&
            seh_read_records(records, rec_n, a.arm_helpers.data(), static_cast<int>(nh), 0, raw_p.data()) &&
            seh_read_records(records, rec_n, a.arm_helpers.data(), static_cast<int>(nh), 4, raw_s.data())) {
            for (size_t k = 0; k < nh; ++k) {
                m_r[k] = raw_r[k] & 0x7FFF;
                m_p[k] = raw_p[k] & 0x7FFF;
                m_s[k] = raw_s[k] & 0x7FFF;
            }
            if (seh_count_channel_readers(records, rec_n, 2, m_r.data(), static_cast<int>(nh), cnt_r.data()) &&
                seh_count_channel_readers(records, rec_n, 0, m_p.data(), static_cast<int>(nh), cnt_p.data()) &&
                seh_count_channel_readers(records, rec_n, 4, m_s.data(), static_cast<int>(nh), cnt_s.data())) {
                for (size_t k = 0; k < nh; ++k) {
                    if (!(raw_r[k] & 0x8000) && cnt_r[k] == 1)
                        a.hlp_rot_idx[k] = m_r[k];
                    if (!(raw_p[k] & 0x8000) && cnt_p[k] == 1)
                        a.hlp_pos_idx[k] = m_p[k];
                    if (!(raw_s[k] & 0x8000) && cnt_s[k] == 1)
                        a.hlp_scl_idx[k] = m_s[k];
                }
            }
        }
    }
    float mt_deg = 0.0f;
    float mt_mm = 0.0f;
    float mt_scl = 0.0f;
    const bool have_scl = a.bind_scale.size() == a.skel.bind_rot.size();
    for (size_t k = 0; k < nh; ++k) {
        const int hb = a.arm_helpers[k];
        if (hb < 0 || hb >= rec_n || (hb < static_cast<int>(a.posed_mask.size()) && !a.posed_mask[hb]))
            continue;
        const int rch = a.hlp_rot_idx[k];
        if (rch >= 0) {
            const Q bq = qnorm(a.skel.bind_rot[hb]);
            const float bind[4] = {bq.x, bq.y, bq.z, bq.w};
            if (record_stats || guard) {
                float out[4]{};
                if (seh_read_channel(frame, rch, frame_bytes, bind, out, 4)) {
                    const Q lq = qnorm(Q{out[0], out[1], out[2], out[3]});
                    const float deg = 2.0f * std::acos(std::fmin(1.0f, std::fabs(qdot(lq, bq)))) * 57.29578f;
                    if (deg > mt_deg)
                        mt_deg = deg;
                    if (guard && (deg > max_deg || fw > 1e-4f)) {
                        // Guard: keep GTA VI's corrective deltoid/bicep/forearm-twist helpers live and only
                        // pull a runaway helper (bistable 120 deg state) back onto the max_deg cone.
                        Q lim = (deg > max_deg && deg > 1e-3f) ? qnorm(slerp(bq, lq, max_deg / deg)) : lq;
                        if (fw > 1e-4f)
                            lim = qnorm(slerp(lim, bq, fw));
                        const float ours[4] = {lim.x, lim.y, lim.z, lim.w};
                        seh_blend_channel(frame, rch, frame_bytes, bind, ours, w, 4);
                    }
                }
            }
            if (!guard)
                seh_blend_channel(frame, rch, frame_bytes, bind, bind, w, 4);
        }
        const int pch = a.hlp_pos_idx[k];
        if (pch >= 0) {
            const V3& bp = a.skel.bind_pos[hb];
            const float bind[4] = {bp.x, bp.y, bp.z, 0.0f};
            if (record_stats || guard) {
                float out[3]{};
                if (seh_read_channel(frame, pch, frame_bytes, bind, out, 3)) {
                    const V3 d{out[0] - bp.x, out[1] - bp.y, out[2] - bp.z};
                    const float dm = len(d);
                    if (dm * 1000.0f > mt_mm)
                        mt_mm = dm * 1000.0f;
                    if (guard && (dm > max_m || fw > 1e-4f)) {
                        const float keep = ((dm > max_m && dm > 1e-6f) ? (max_m / dm) : 1.0f) * (1.0f - fw);
                        const V3 lim = bp + d * keep;
                        const float ours[4] = {lim.x, lim.y, lim.z, 0.0f};
                        seh_blend_channel(frame, pch, frame_bytes, bind, ours, w, 3);
                    }
                }
            }
            if (!guard)
                seh_blend_channel(frame, pch, frame_bytes, bind, bind, w, 3);
        }
        const int sch = a.hlp_scl_idx[k];
        if (sch >= 0 && have_scl && record_stats) {
            const Q& bs = a.bind_scale[hb];
            const float bind[4] = {bs.x, bs.y, bs.z, bs.w};
            float out[3]{};
            if (seh_read_channel(frame, sch, frame_bytes, bind, out, 3)) {
                const float ds = std::fmax(std::fabs(out[0] - bs.x), std::fmax(std::fabs(out[1] - bs.y), std::fabs(out[2] - bs.z)));
                if (ds > mt_scl)
                    mt_scl = ds;
            }
        }
    }
    if (record_stats) {
        a.mt_hlp_deg.store(mt_deg, std::memory_order_relaxed);
        a.mt_hlp_mm.store(mt_mm, std::memory_order_relaxed);
        a.mt_hlp_scl.store(mt_scl, std::memory_order_relaxed);
    }
}

void apply(Active& a, float* frame, uint8_t* records, int rec_count, size_t frame_bytes, PassKind pass, double now,
           int* out_marker_idx, uint32_t out_marker_bits[4], float weight_override = -1.0f, float hlp_w_override = -1.0f,
           const HandIKTarget* hand_ik = nullptr)
{
    std::unique_lock lock(a.mtx);
    if ((pass == kPassPose || pass == kPassFastPose) && a.prep.load(std::memory_order_relaxed) == 0)
        a.prep.store(prepare(a, frame, records, pass == kPassFastPose ? rec_count : 0) ? 1 : -1, std::memory_order_release);
    if (a.prep.load(std::memory_order_relaxed) != 1) {
        a.bail.store(1, std::memory_order_relaxed);
        return;
    }
    if (!is_valid_frame_ptr(frame) || !is_valid_ptr(records)) {
        a.bail.store(2, std::memory_order_relaxed);
        return;
    }

    const auto* st = static_cast<const uint8_t*>(a.state);
    const int n = static_cast<int>(a.skel.parent.size());
    if (seh_bone_count(st) != n) {
        a.bail.store(3, std::memory_order_relaxed);
        return;
    }
    const int rec_n = (rec_count > 0 && rec_count < n) ? rec_count : n;
    a.posed_mask.assign(n, 0);
    if (pass == kPassFastPose) {
        for (int b = 0; b < rec_n; ++b)
            a.posed_mask[b] = 1u;
    } else if (!seh_bone_posed_mask(st, n, a.posed_mask.data())) {
        a.bail.store(4, std::memory_order_relaxed);
        return;
    }
    a.bail.store(0, std::memory_order_relaxed);

    const float raw_w = compute_weight(a, now);
    const double ts = a.t_stop.load(std::memory_order_acquire);
    if (ts > 0 && raw_w <= 0.0f && weight_override < 0.0f) {
        a.finished.store(true, std::memory_order_release);
        return;
    }
    const float w = (weight_override >= 0.0f) ? weight_override : raw_w;
    const float cur_rate = a.rate.load(std::memory_order_relaxed);
    if (!a.rate_driven && std::fabs(cur_rate - 1.0f) < 1e-4f) {
        a.anim_t = std::fmax(0.0, now - a.t_start);
        a.last_eval_now = now;
    } else {
        if (!a.rate_driven) {
            a.rate_driven = true;
            a.anim_t = std::fmax(0.0, now - a.t_start);
            a.last_eval_now = now;
        }
        double dt = now - a.last_eval_now;
        if (dt > 0.0) {
            if (dt > 0.1)
                dt = 0.1;
            a.anim_t += dt * static_cast<double>(cur_rate);
            a.last_eval_now = now;
        }
    }
    const int count = static_cast<int>(a.rt.write.size());
    std::vector<int>& idx = a.rot_index;
    idx.resize(count);
    if (!seh_read_records(records, rec_n, a.rt.write.data(), count, 2, idx.data()))
        return;
    std::vector<int>& readers = a.shared_check;
    readers.resize(count);
    a.masked.resize(count);
    for (int i = 0; i < count; ++i)
        a.masked[i] = idx[i] & 0x7FFF;
    if (!seh_count_channel_readers(records, rec_n, 2, a.masked.data(), count, readers.data()))
        return;

    // Read current frame's live SKEL_ROOT rotation (parent < 0) so any tilt/roll/turn on
    // SKEL_ROOT is cancelled in real time instead of tilting the dancing body.
    Q live_root_rot = a.skel.bind_rot[0];
    if (rec_n > 0 && a.posed_mask[0]) {
        int r0 = 0;
        const int b0 = 0;
        if (seh_read_records(records, rec_n, &b0, 1, 2, &r0) && !(r0 & 0x8000)) {
            const Q& bq = a.skel.bind_rot[0];
            const float bind[4] = {bq.x, bq.y, bq.z, bq.w};
            float out[4]{};
            if (seh_read_channel(frame, r0 & 0x7FFF, frame_bytes, bind, out, 4))
                live_root_rot = qnorm(Q{out[0], out[1], out[2], out[3]});
        }
    }

    // Build writability mask BEFORE evaluate() so children of missing-track LOD parents
    // compute exact local rotations relative to the parent's actual rotation in `frame`.
    a.writable.resize(count);
    a.fallback_lrot.resize(count);
    int no_track = 0, shared = 0;
    for (int i = 0; i < count; ++i) {
        const int b = a.rt.write[i];
        const bool has_track = !(idx[i] & 0x8000);
        const bool is_shared = has_track && readers[i] > 1;
        const bool ok_w = has_track && !is_shared && b >= 0 && b < rec_n && a.posed_mask[b];
        a.writable[i] = ok_w ? 1u : 0u;
        if (!has_track)
            ++no_track;
        else if (is_shared)
            ++shared;
        if (!ok_w) {
            Q actual = (b >= 0 && b < n) ? a.skel.bind_rot[b] : Q{};
            if (has_track && b >= 0 && b < rec_n && a.posed_mask[b]) {
                const float bind[4] = {actual.x, actual.y, actual.z, actual.w};
                float out[4]{};
                if (seh_read_channel(frame, a.masked[i], frame_bytes, bind, out, 4))
                    actual = qnorm(Q{out[0], out[1], out[2], out[3]});
            }
            a.fallback_lrot[i] = actual;
        }
    }

    a.rt.use_elbow_hinge = g.arm_elbow_hinge.load(std::memory_order_relaxed);
    a.rt.use_clavicle_clamp = g.arm_clav_clamp.load(std::memory_order_relaxed);
    a.rt.evaluate(*a.clip, a.skel, static_cast<float>(std::fmax(0.0, a.anim_t)), a.rot, a.pos,
                  &live_root_rot, a.writable.data(), a.fallback_lrot.data(), hand_ik,
                  a.prop_ground.load(std::memory_order_relaxed));

    int written = 0;
    for (int i = 0; i < count; ++i) {
        if (!a.writable[i])
            continue;
        const int b = a.rt.write[i];
        const Q& bq = a.skel.bind_rot[b];
        const float bind[4] = {bq.x, bq.y, bq.z, bq.w};
        const float ours[4] = {a.rot[i].x, a.rot[i].y, a.rot[i].z, a.rot[i].w};
        uint32_t wbits[4]{};
        if (seh_blend_channel(frame, a.masked[i], frame_bytes, bind, ours, w, 4, wbits)) {
            if (written == 0 && out_marker_idx && out_marker_bits) {
                *out_marker_idx = a.masked[i];
                std::memcpy(out_marker_bits, wbits, 16);
            }
            ++written;
        }
    }
    // For LOD/crowd peds whose crExpressions job never runs (expr_calls == 0), drive RB_*
    // shoulder/forearm roll bones directly from the posed UpperArm / Hand axial twist so
    // shoulders and forearms deform smoothly instead of staying frozen at idle roll.
    if (a.clip->version >= 3 && a.expr_calls.load(std::memory_order_relaxed) == 0) {
        auto twist_x_of = [](Q q) -> float {
            q = qnorm(q);
            if (q.w < 0.0f)
                q = {-q.x, -q.y, -q.z, -q.w};
            const float l = std::hypot(q.x, q.w);
            if (l < 1e-6f)
                return 0.0f;
            return 2.0f * std::atan2(q.x / l, q.w / l);
        };
        auto write_rb = [&](int rb, Q target_q) {
            if (rb < 0 || rb >= rec_n || !a.posed_mask[rb])
                return;
            int ridx = 0;
            if (!seh_read_records(records, rec_n, &rb, 1, 2, &ridx) || (ridx & 0x8000))
                return;
            const int rmasked = ridx & 0x7FFF;
            int rcnt = 0;
            if (!seh_count_channel_readers(records, rec_n, 2, &rmasked, 1, &rcnt) || rcnt != 1)
                return;
            const Q& bq = a.skel.bind_rot[rb];
            const float bind[4] = {bq.x, bq.y, bq.z, bq.w};
            const float ours[4] = {target_q.x, target_q.y, target_q.z, target_q.w};
            seh_blend_channel(frame, rmasked, frame_bytes, bind, ours, w, 4);
        };
        for (int side = 0; side < 2; ++side) {
            const int wi_u = a.rt.arm_write_idx[side][0];
            const int wi_h = a.rt.arm_write_idx[side][2];
            const int bu = a.rt.arm_bones[side][0];
            const int bf = a.rt.arm_bones[side][1];
            const int bh = a.rt.arm_bones[side][2];
            if (a.rb_arm[side] >= 0 && wi_u >= 0 && bu >= 0 && a.writable[wi_u]) {
                const Q dq = mul(conj(a.skel.bind_rot[bu]), a.rot[wi_u]);
                const float tw = twist_x_of(dq);
                const float half = -0.5f * tw;
                const Q rx{std::sin(0.5f * half), 0.0f, 0.0f, std::cos(0.5f * half)};
                if (a.skel.parent[a.rb_arm[side]] == bu) {
                    write_rb(a.rb_arm[side], qnorm(mul(a.skel.bind_rot[a.rb_arm[side]], rx)));
                }
            }
            if (a.rb_fore[side] >= 0 && wi_h >= 0 && bh >= 0 && bf >= 0 && a.writable[wi_h]) {
                const Q dq = mul(conj(a.skel.bind_rot[bh]), a.rot[wi_h]);
                const float tw = twist_x_of(dq);
                const float half = 0.5f * tw;
                const Q rx{std::sin(0.5f * half), 0.0f, 0.0f, std::cos(0.5f * half)};
                if (a.skel.parent[a.rb_fore[side]] == bf) {
                    write_rb(a.rb_fore[side], qnorm(mul(a.skel.bind_rot[a.rb_fore[side]], rx)));
                }
            }
        }
    }
    // body height / sway: SKEL_ROOT (preferred) or pelvis/spine_root, skipping shared channels
    int pos_written = 0;
    for (size_t k = 0; k < a.rt.pos_bones.size() && k < a.pos.size(); ++k) {
        int pidx = 0;
        const int pb = a.rt.pos_bones[k];
        if (pb < 0 || pb >= rec_n || !a.posed_mask[pb])
            continue;
        if (seh_read_records(records, rec_n, &pb, 1, 0, &pidx) && !(pidx & 0x8000)) {
            const int pmasked = pidx & 0x7FFF;
            int preaders = 0;
            if (seh_count_channel_readers(records, rec_n, 0, &pmasked, 1, &preaders) && preaders <= 1) {
                const V3& bp = a.skel.bind_pos[pb];
                const float bind[4] = {bp.x, bp.y, bp.z, 0};
                const float ours[4] = {a.pos[k].x, a.pos[k].y, a.pos[k].z, 0};
                if (seh_blend_channel(frame, pmasked, frame_bytes, bind, ours, w, 3))
                    ++pos_written;
            }
        }
    }
    // On kPassPose (AFTER GTA VI's 0x048B0590 expression/cloth pass and right BEFORE eval_pose
    // skins the mesh), reset dedicated arm/shoulder helper bones (rot & pos) to bind pose
    // (blended by hlp_w, kept at 1.0 during active emote-to-emote switches so idle never flashes).
    if (pass == kPassPose) {
        const float hw = (hlp_w_override >= 0.0f) ? hlp_w_override : w;
        reset_arm_helpers(a, frame, records, rec_n, frame_bytes, hw, true);
    }

    // Trigger GTA VI's cloth solver reset once after blend-in/emote switch finishes (never on
    // short 0.5s loops like Best Mates/Take The L/Floss where periodic resets could twitch hem cloth).
    if (pass == kPassPose && a.clip && w >= 0.999f && !a.blend_reset_done &&
        a.t_stop.load(std::memory_order_relaxed) == 0.0) {
        a.blend_reset_done = true;
        const int hi_s = g.slot_hi.load(std::memory_order_relaxed);
        for (int si = 0; si < hi_s; ++si) {
            if (g.slots[si].cur.load(std::memory_order_relaxed) == &a) {
                g.slots[si].reset_gen.fetch_add(1u, std::memory_order_release);
                break;
            }
        }
    }

    // Optional 902-bone Loop-1 vs Loop-N diff on slot 0 (disabled by default to keep pose pass hitch-free;
    // opt in via [debug] loop_diff=1 in vi-emotes-pose.ini).
    if (g.diag_loop_diff.load(std::memory_order_relaxed) && pass == kPassPose && a.clip && a.clip->loop &&
        w >= 0.999f && a.t_stop.load(std::memory_order_relaxed) == 0.0 &&
        g.slots[0].cur.load(std::memory_order_relaxed) == &a) {
        const double intro_d = static_cast<double>(a.clip->intro_duration());
        const double loop_d = (a.clip->frames > a.clip->loop_start && a.clip->fps > 0.0f)
                                  ? static_cast<double>(a.clip->frames - a.clip->loop_start) / a.clip->fps
                                  : 0.0;
        if (loop_d >= 1.5 && a.anim_t >= intro_d + 1.0) {
            const double rel = a.anim_t - intro_d;
            const int lidx = static_cast<int>(rel / loop_d);
            const double phase = std::fmod(rel, loop_d);
            if (!a.snap_taken && lidx == 0) {
                a.snap_rot.assign(n, Q{});
                a.snap_pos.assign(n, V3{});
                a.snap_has_r.assign(n, 0);
                a.snap_has_p.assign(n, 0);
                for (int b = 0; b < rec_n; ++b) {
                    if (!a.posed_mask[b])
                        continue;
                    int ridx = 0, pidx = 0;
                    if (seh_read_records(records, rec_n, &b, 1, 2, &ridx) && !(ridx & 0x8000)) {
                        const Q& bq = a.skel.bind_rot[b];
                        const float bind[4] = {bq.x, bq.y, bq.z, bq.w};
                        float out[4]{};
                        if (seh_read_channel(frame, ridx & 0x7FFF, frame_bytes, bind, out, 4)) {
                            a.snap_rot[b] = qnorm(Q{out[0], out[1], out[2], out[3]});
                            a.snap_has_r[b] = 1u;
                        }
                    }
                    if (seh_read_records(records, rec_n, &b, 1, 0, &pidx) && !(pidx & 0x8000)) {
                        const V3& bp = a.skel.bind_pos[b];
                        const float bind[4] = {bp.x, bp.y, bp.z, 0.0f};
                        float out[3]{};
                        if (seh_read_channel(frame, pidx & 0x7FFF, frame_bytes, bind, out, 3)) {
                            a.snap_pos[b] = {out[0], out[1], out[2]};
                            a.snap_has_p[b] = 1u;
                        }
                    }
                }
                a.snap_phase = phase;
                a.snap_loop_idx = 0;
                a.snap_taken = true;
            } else if (a.snap_taken && lidx > a.snap_loop_idx && std::fabs(phase - a.snap_phase) < 0.045) {
                a.snap_loop_idx = lidx;
                struct DiffItem {
                    int b, p;
                    float deg, mm;
                    bool wr;
                };
                std::vector<DiffItem> items;
                float wr_max_deg = 0.0f;
                for (int b = 0; b < rec_n; ++b) {
                    if (!a.posed_mask[b])
                        continue;
                    float deg = 0.0f, mm = 0.0f;
                    if (a.snap_has_r[b]) {
                        int ridx = 0;
                        if (seh_read_records(records, rec_n, &b, 1, 2, &ridx) && !(ridx & 0x8000)) {
                            const Q& bq = a.skel.bind_rot[b];
                            const float bind[4] = {bq.x, bq.y, bq.z, bq.w};
                            float out[4]{};
                            if (seh_read_channel(frame, ridx & 0x7FFF, frame_bytes, bind, out, 4)) {
                                const Q lq = qnorm(Q{out[0], out[1], out[2], out[3]});
                                deg = 2.0f * std::acos(std::fmin(1.0f, std::fabs(qdot(lq, a.snap_rot[b])))) * 57.29578f;
                            }
                        }
                    }
                    if (a.snap_has_p[b]) {
                        int pidx = 0;
                        if (seh_read_records(records, rec_n, &b, 1, 0, &pidx) && !(pidx & 0x8000)) {
                            const V3& bp = a.skel.bind_pos[b];
                            const float bind[4] = {bp.x, bp.y, bp.z, 0.0f};
                            float out[3]{};
                            if (seh_read_channel(frame, pidx & 0x7FFF, frame_bytes, bind, out, 3)) {
                                mm = len(V3{out[0] - a.snap_pos[b].x, out[1] - a.snap_pos[b].y, out[2] - a.snap_pos[b].z}) * 1000.0f;
                            }
                        }
                    }
                    const bool is_wr = a.rt.in_write[b] != 0;
                    if (is_wr && deg > wr_max_deg)
                        wr_max_deg = deg;
                    if (deg > 2.0f || mm > 2.0f)
                        items.push_back({b, a.skel.parent[b], deg, mm, is_wr});
                }
                std::sort(items.begin(), items.end(), [](const DiffItem& x, const DiffItem& y) {
                    return (x.deg + x.mm * 0.5f) > (y.deg + y.mm * 0.5f);
                });
                char dbuf[512];
                int dlen = std::snprintf(dbuf, sizeof(dbuf), "L1->L%d (ph=%.2fs, wr_max=%.1fd, changed=%zu):",
                                         lidx + 1, phase, wr_max_deg, items.size());
                for (size_t k = 0; k < items.size() && k < 6 && dlen > 0 && dlen < static_cast<int>(sizeof(dbuf)) - 48; ++k) {
                    dlen += std::snprintf(dbuf + dlen, sizeof(dbuf) - dlen, " %sb%d/p%d:%.1fd/%.1fmm",
                                          items[k].wr ? "*" : "", items[k].b, items[k].p, items[k].deg, items[k].mm);
                }
                a.diff_report = dbuf;
                a.diff_ready.store(true, std::memory_order_release);
            }
        }
    }
    bump_pass_counter(a, pass);
    if (written >= 8) a.pose_applied.store(true, std::memory_order_release);
    if (written > 0 || pass == kPassPose || pass == kPassFastPose) {
        a.written.store(written, std::memory_order_relaxed);
        a.pos_written.store(pos_written, std::memory_order_relaxed);
        a.no_track.store(no_track, std::memory_order_relaxed);
        a.shared.store(shared, std::memory_order_relaxed);
    }
}

void apply_guarded(Active* a, void* state, float* frame, uint8_t* records, int rec_count, size_t frame_bytes,
                   PassKind pass, double now, int* out_marker_idx, uint32_t out_marker_bits[4],
                   float weight_override = -1.0f, float hlp_w_override = -1.0f, const HandIKTarget* hand_ik = nullptr)
{
    if (!a || a->state != state || a->finished.load(std::memory_order_acquire))
        return;
    if (pass != kPassPose && pass != kPassFastPose && a->prep.load(std::memory_order_acquire) != 1)
        return;
    a->in_use.fetch_add(1, std::memory_order_acq_rel);
    apply(*a, frame, records, rec_count, frame_bytes, pass, now, out_marker_idx, out_marker_bits,
          weight_override, hlp_w_override, hand_ik);
    a->in_use.fetch_sub(1, std::memory_order_acq_rel);
}

void apply_slot(Slot& sl, int slot_idx, void* state, float* frame, uint8_t* records, int rec_count, size_t frame_bytes,
                PassKind pass)
{
    Active* cur = sl.cur.load(std::memory_order_acquire);
    if (!cur || cur->state != state)
        return;
    if (pass == kPassPose || pass == kPassFastPose)
        cur->seen.fetch_add(1, std::memory_order_relaxed);
    if (pass == kPassCloth && slot_idx > 0)
        g.npc_cloth_hits.fetch_add(1, std::memory_order_relaxed);
    if ((pass == kPassPose || pass == kPassFastPose) && cur->prep.load(std::memory_order_acquire) == 0)
        prepare_guarded(cur, state, frame, records, pass == kPassFastPose ? rec_count : 0);

    std::unique_lock slot_lock(sl.frame_mtx);
    cur = sl.cur.load(std::memory_order_acquire);
    if (!cur || cur->state != state)
        return;

    const double now = anim_now_s();
    const bool cur_ready = cur->prep.load(std::memory_order_acquire) == 1;
    const float w_cur = cur_ready ? compute_weight(*cur, now) : 0.0f;
    Active* prev = sl.prev.load(std::memory_order_acquire);
    const bool prev_alive = prev && prev->state == state && !prev->finished.load(std::memory_order_acquire) &&
                            prev->prep.load(std::memory_order_acquire) == 1;
    const bool switching = cur_ready && prev_alive && w_cur < 0.999f &&
                           cur->t_stop.load(std::memory_order_acquire) == 0.0;
    const float hlp_w = switching ? 1.0f : w_cur;

    // Per-frame dedup:
    // - Always dedup repeated cloth_job passes on the same frame so concurrent cloth threads
    //   never write while another cloth solver is reading `frame`.
    // - During partial blends (w < 1.0), also dedup across expr/pose passes so slerps never
    //   compound ??? EXCEPT always run reset_arm_helpers on kPassPose so idle helpers never flash
    //   during the 0.30s emote-to-emote switch transition!
    const bool allow_dedup = (pass == kPassCloth) || !cur_ready || (w_cur < 0.999f);
    if (allow_dedup && sl.last_frame == frame && sl.last_ch_idx >= 0 && (now - sl.last_write_time) < 0.015) {
        uint32_t cur_bits[4]{};
        if (seh_read_raw16(frame, sl.last_ch_idx, frame_bytes, cur_bits) &&
            std::memcmp(cur_bits, sl.last_ch_bits, 16) == 0) {
            if (pass == kPassPose && cur_ready && hlp_w > 1e-4f) {
                cur->in_use.fetch_add(1, std::memory_order_acq_rel);
                {
                    std::unique_lock lk(cur->mtx);
                    const int n = static_cast<int>(cur->skel.parent.size());
                    const int rec_n = (rec_count > 0 && rec_count < n) ? rec_count : n;
                    reset_arm_helpers(*cur, frame, records, rec_n, frame_bytes, hlp_w, false);
                }
                cur->in_use.fetch_sub(1, std::memory_order_acq_rel);
            }
            bump_pass_counter(*cur, pass);
            if (pass == kPassPose || pass == kPassFastPose)
                sl.last_frame = nullptr;
            return;
        }
    }

    HandIKTarget ik[2]{};
    bool any_ik = false;
    if (cur_ready && cur->t_stop.load(std::memory_order_acquire) == 0.0) {
        for (int side = 0; side < 2; ++side) {
            const double st = sl.hand_ik[side].stamp.load(std::memory_order_acquire);
            float w_ik = sl.hand_ik[side].w.load(std::memory_order_relaxed);
            if (w_ik > 1e-4f && st > 0.0) {
                const double age = now - st;
                if (age > 0.15) {
                    const float fade = static_cast<float>(1.0 - (age - 0.15) / 0.25);
                    w_ik = (fade > 0.0f) ? (w_ik * fade) : 0.0f;
                }
                if (w_ik > 1e-4f) {
                    ik[side].delta_body = {
                        sl.hand_ik[side].dx.load(std::memory_order_relaxed),
                        sl.hand_ik[side].dy.load(std::memory_order_relaxed),
                        sl.hand_ik[side].dz.load(std::memory_order_relaxed),
                    };
                    ik[side].weight = w_ik;
                    any_ik = true;
                }
            }
        }
    }

    int marker_idx = -1;
    uint32_t marker_bits[4]{};
    if (cur_ready) {
        if (switching) {
            // Keep outgoing emote at full weight (1.0) during the switch blend so GTA VI's
            // underlying idle stance (e.g. crossed arms) can never bleed through between emotes!
            const double pts = prev->t_stop.load(std::memory_order_acquire);
            const float prev_w = (pts <= 0.0 || pts >= now - 0.05) ? 1.0f : -1.0f;
            apply_guarded(prev, state, frame, records, rec_count, frame_bytes, pass, now, &marker_idx, marker_bits, prev_w, 0.0f, nullptr);
        }
        apply_guarded(cur, state, frame, records, rec_count, frame_bytes, pass, now, &marker_idx, marker_bits, -1.0f, hlp_w, any_ik ? ik : nullptr);
    } else if (prev_alive) {
        // Never drop clothes/expressions back to idle for a frame while cur is preparing
        apply_guarded(prev, state, frame, records, rec_count, frame_bytes, pass, now, &marker_idx, marker_bits, 1.0f, 1.0f, nullptr);
    } else {
        cur->job_skips.fetch_add(1, std::memory_order_relaxed);
    }

    if (pass == kPassPose || pass == kPassFastPose) {
        sl.last_frame = nullptr;
    } else if (marker_idx >= 0) {
        sl.last_frame = frame;
        sl.last_write_time = now;
        sl.last_ch_idx = marker_idx;
        std::memcpy(sl.last_ch_bits, marker_bits, 16);
    }
}

void apply_job_frame(void* job, PassKind pass, void** out_reset_solver = nullptr)
{
    if (out_reset_solver)
        *out_reset_solver = nullptr;
    const int hi = g.slot_hi.load(std::memory_order_acquire);
    if (hi <= 0)
        return;
    void* state = nullptr;
    float* frame = nullptr;
    uint8_t* records = nullptr;
    int rec_count = 0;
    size_t frame_bytes = 0;
    bool d2_4 = false;
    bool sig_miss = false;
    void* solver = nullptr;
    const bool ok = seh_job_extract(job, g.base, pass, &state, &frame, &records, &rec_count, &frame_bytes,
                                    &d2_4, &sig_miss, &solver);
    if (!state)
        return;
    for (int i = 0; i < hi; ++i) {
        Slot& sl = g.slots[i];
        Active* cur = sl.cur.load(std::memory_order_acquire);
        if (!cur || cur->state != state)
            continue;
        if (pass == kPassCloth) {
            if (d2_4)
                g.cloth_d2_4.fetch_add(1, std::memory_order_relaxed);
            if (sig_miss)
                g.cloth_sig_miss.fetch_add(1, std::memory_order_relaxed);
        }
        if (ok)
            apply_slot(sl, i, state, frame, records, rec_count, frame_bytes, pass);
        if (pass == kPassCloth && solver && out_reset_solver) {
            const uint32_t gen = sl.reset_gen.load(std::memory_order_acquire);
            if (gen > 0) {
                void* key = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(solver) | (d2_4 ? 1u : 0u));
                std::unique_lock lk(sl.frame_mtx);
                if (sl.reset_done_gen != gen) {
                    sl.reset_done_gen = gen;
                    sl.reset_done_cnt = 0;
                }
                bool already = false;
                for (int k = 0; k < sl.reset_done_cnt; ++k) {
                    if (sl.reset_done_solvers[k] == key) {
                        already = true;
                        break;
                    }
                }
                if (!already && sl.reset_done_cnt < 8) {
                    sl.reset_done_solvers[sl.reset_done_cnt++] = key;
                    *out_reset_solver = solver;
                }
            }
        }
        break;
    }
}

uintptr_t on_eval_pose(void* state, float* frame, uint8_t* records, uintptr_t defaults)
{
    poll_engine_pause();
    const int hi = g.slot_hi.load(std::memory_order_acquire);
    if (hi > 0 && is_valid_frame_ptr(frame) && is_valid_ptr(records)) {
        for (int i = 0; i < hi; ++i) {
            Slot& sl = g.slots[i];
            Active* cur = sl.cur.load(std::memory_order_acquire);
            if (!cur || cur->state != state)
                continue;
            apply_slot(sl, i, state, frame, records, 0, 0, kPassPose);
            break;
        }
    }
    return g.original(state, frame, records, defaults);
}

uint8_t on_fast_pose_job(void* job)
{
    poll_engine_pause();
    const int hi = g.slot_hi.load(std::memory_order_acquire);
    if (hi > 0) {
        void* state = nullptr;
        float* frame = nullptr;
        uint8_t* records = nullptr;
        int fast_n = 0;
        if (seh_fast_pose_extract(job, &state, &frame, &records, &fast_n)) {
            for (int i = 0; i < hi; ++i) {
                Slot& sl = g.slots[i];
                Active* cur = sl.cur.load(std::memory_order_acquire);
                if (!cur || cur->state != state)
                    continue;
                apply_slot(sl, i, state, frame, records, fast_n, 0, kPassFastPose);
                break;
            }
        }
    }
    return g.fast_pose_original(job);
}

void clean_arm_helpers_after_cloth(void* job)
{
    const int hi = g.slot_hi.load(std::memory_order_acquire);
    if (hi <= 0)
        return;
    void* state = nullptr;
    float* frame = nullptr;
    uint8_t* records = nullptr;
    int rec_count = 0;
    size_t frame_bytes = 0;
    if (!seh_job_extract(job, g.base, kPassCloth, &state, &frame, &records, &rec_count, &frame_bytes, nullptr, nullptr) || !state)
        return;
    for (int i = 0; i < hi; ++i) {
        Slot& sl = g.slots[i];
        Active* cur = sl.cur.load(std::memory_order_acquire);
        if (!cur || cur->state != state)
            continue;
        std::unique_lock slot_lock(sl.frame_mtx);
        cur = sl.cur.load(std::memory_order_acquire);
        if (!cur || cur->state != state || cur->finished.load(std::memory_order_acquire) ||
            cur->prep.load(std::memory_order_acquire) != 1)
            break;
        cur->in_use.fetch_add(1, std::memory_order_acq_rel);
        {
            std::unique_lock lk(cur->mtx);
            const int n = static_cast<int>(cur->skel.parent.size());
            const int rec_n = (rec_count > 0 && rec_count < n) ? rec_count : n;
            const double now = anim_now_s();
            Active* prev = sl.prev.load(std::memory_order_acquire);
            const bool prev_alive = prev && prev->state == state && !prev->finished.load(std::memory_order_acquire) &&
                                    prev->prep.load(std::memory_order_acquire) == 1;
            const float w_cur = compute_weight(*cur, now);
            const bool switching = cur->t_stop.load(std::memory_order_acquire) == 0.0 && prev_alive && w_cur < 0.999f;
            const float w = switching ? 1.0f : w_cur;
            reset_arm_helpers(*cur, frame, records, rec_n, frame_bytes, w, false);
        }
        cur->in_use.fetch_sub(1, std::memory_order_acq_rel);
        break;
    }
}

uint8_t on_cloth_job(void* job)
{
    void* reset_solver = nullptr;
    apply_job_frame(job, kPassCloth, &reset_solver);
    bool had_bit = false;
    bool did_reset = false;
    if (reset_solver) {
        did_reset = seh_solver_reset_begin(reset_solver, &had_bit);
        if (did_reset)
            g.cloth_resets.fetch_add(1, std::memory_order_relaxed);
    }
    const uint8_t ret = g.cloth_original(job);
    if (did_reset)
        seh_solver_reset_end(reset_solver, had_bit);
    // Clean arm helpers immediately after each 0x048B0590 pass so subsequent cloth/collision passes
    // collide the T-shirt sleeves against the exact same clean arm geometry that eval_pose skins.
    clean_arm_helpers_after_cloth(job);
    return ret;
}

uint8_t on_expr_job(void* job)
{
    // 0x0435EC20 is crmtMotionTree::Evaluate: it builds `frame` from scratch (overwriting anything
    // written beforehand). Run our pose + arm-helper reset IMMEDIATELY AFTER it finishes so cloth,
    // expressions (0x048B0590), and eval_pose all see our clean posed frame with zero idle bleed.
    const uint8_t ret = g.expr_original(job);
    apply_job_frame(job, kPassExpr);
    return ret;
}

// ---- mouse wheel + cursor delta/click hook (active only while the emote wheel is open) --------
// Raw mouse deltas are sniffed read-only from GetRawInputData / GetRawInputBuffer (never stealing
// RegisterRawInputDevices from larp-znver5.exe or SDL3.dll), with WH_MOUSE_LL WM_MOUSEMOVE fallback.

bool fg_is_self()
{
    DWORD fg_pid = 0;
    const HWND fg = GetForegroundWindow();
    if (fg)
        GetWindowThreadProcessId(fg, &fg_pid);
    return fg_pid == g.self_pid;
}

inline void sniff_raw_mouse_entry(RAWINPUT* ri, uint32_t src_bit, bool consume)
{
    if (!ri || ri->header.dwType != RIM_TYPEMOUSE)
        return;
    if ((ri->data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE) == 0) {
        const LONG dx = ri->data.mouse.lLastX;
        const LONG dy = ri->data.mouse.lLastY;
        if (dx != 0 || dy != 0) {
            g.mouse_last_raw_ms.store(GetTickCount64(), std::memory_order_relaxed);
            g.mouse_src_mask.fetch_or(src_bit, std::memory_order_relaxed);
            if (dx != 0)
                g.mouse_dx.fetch_add(dx, std::memory_order_relaxed);
            if (dy != 0)
                g.mouse_dy.fetch_add(dy, std::memory_order_relaxed);
        }
        if (consume) {
            // Lock camera look while the emote wheel is open (game sees zero raw mouse movement)
            ri->data.mouse.lLastX = 0;
            ri->data.mouse.lLastY = 0;
        }
    }
    if (consume) {
        // Also strip raw mouse down clicks & wheel so LMB/RMB/scroll never shoot/aim/switch weapons
        // (keep button-UP flags intact so nothing ever gets stuck held).
        ri->data.mouse.usButtonFlags &= ~(RI_MOUSE_LEFT_BUTTON_DOWN | RI_MOUSE_RIGHT_BUTTON_DOWN | RI_MOUSE_WHEEL);
    }
}

LRESULT CALLBACK low_level_mouse_proc(int code, WPARAM wParam, LPARAM lParam)
{
    static POINT last_ll_pt{};
    static bool has_ll_pt = false;
    if (code >= 0) {
        if (wParam == WM_LBUTTONUP && g.swallowed_lmb.exchange(false, std::memory_order_acq_rel))
            return 1;
        if (wParam == WM_RBUTTONUP && g.swallowed_rmb.exchange(false, std::memory_order_acq_rel))
            return 1;
        if (!g.wheel_open.load(std::memory_order_relaxed)) {
            has_ll_pt = false;
        } else if (fg_is_self()) {
            if (wParam == WM_MOUSEMOVE) {
                const auto* ms = reinterpret_cast<const MSLLHOOKSTRUCT*>(lParam);
                if (g.ll_need_reset.exchange(false, std::memory_order_acq_rel) || !has_ll_pt) {
                    last_ll_pt = ms->pt;
                    has_ll_pt = true;
                } else {
                    const LONG dx = ms->pt.x - last_ll_pt.x;
                    const LONG dy = ms->pt.y - last_ll_pt.y;
                    last_ll_pt = ms->pt;
                    const uint64_t raw_age = GetTickCount64() - g.mouse_last_raw_ms.load(std::memory_order_relaxed);
                    if (raw_age > 120u && (dx != 0 || dy != 0) && std::abs(dx) < 500 && std::abs(dy) < 500) {
                        g.mouse_src_mask.fetch_or(4u, std::memory_order_relaxed);
                        if (dx != 0)
                            g.mouse_dx.fetch_add(dx, std::memory_order_relaxed);
                        if (dy != 0)
                            g.mouse_dy.fetch_add(dy, std::memory_order_relaxed);
                    }
                }
            } else if (wParam == WM_MOUSEWHEEL) {
                const auto* ms = reinterpret_cast<const MSLLHOOKSTRUCT*>(lParam);
                const int16_t delta = static_cast<int16_t>(HIWORD(ms->mouseData));
                if (delta != 0) {
                    g.wheel_accum.fetch_add(delta, std::memory_order_acq_rel);
                    return 1; // consume so scrolling emote pages does not switch weapons
                }
            } else if (wParam == WM_LBUTTONDOWN) {
                g.mouse_lmb.store(1, std::memory_order_release);
                g.swallowed_lmb.store(true, std::memory_order_release);
                return 1; // consume so clicking an emote never punches/shoots
            } else if (wParam == WM_RBUTTONDOWN) {
                g.mouse_rmb.store(1, std::memory_order_release);
                g.swallowed_rmb.store(true, std::memory_order_release);
                return 1; // consume so right-click cancel never aims
            }
        }
    }
    return CallNextHookEx(nullptr, code, wParam, lParam);
}

DWORD WINAPI wheel_thread_proc(LPVOID)
{
    const HHOOK hhk = SetWindowsHookExW(WH_MOUSE_LL, &low_level_mouse_proc, nullptr, 0);
    if (!hhk)
        return 0;
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    UnhookWindowsHookEx(hhk);
    return 0;
}

// ---- script tick ---------------------------------------------------------------------------------

std::string json_str(std::string_view json, std::string_view key)
{
    const std::string pat = "\"" + std::string(key) + "\"";
    size_t p = json.find(pat);
    if (p == std::string_view::npos)
        return {};
    p = json.find(':', p + pat.size());
    if (p == std::string_view::npos)
        return {};
    p = json.find('"', p);
    if (p == std::string_view::npos)
        return {};
    const size_t e = json.find('"', p + 1);
    if (e == std::string_view::npos)
        return {};
    return std::string(json.substr(p + 1, e - p - 1));
}

std::string hex_of(const uint8_t handle[16])
{
    static const char* digits = "0123456789abcdef";
    std::string h(32, '0');
    for (int i = 0; i < 16; ++i) {
        h[2 * i] = digits[handle[i] >> 4];
        h[2 * i + 1] = digits[handle[i] & 15];
    }
    return h;
}

// tells the Luau mod what happened (script tick thread: delivered at once)
void status(const std::string& json)
{
    g.host.emit_event("vi_emotes:pose_status", json, VISE_EVENT_EMIT_EXCLUDE_SELF);
}

void retire(Active* a)
{
    if (!a)
        return;
    a->retired_at = now_s();
    g.retired.push_back(a);
}

void clear_hand_ik(Slot& sl)
{
    for (int side = 0; side < 2; ++side) {
        sl.hand_ik[side].dx.store(0.0f, std::memory_order_relaxed);
        sl.hand_ik[side].dy.store(0.0f, std::memory_order_relaxed);
        sl.hand_ik[side].dz.store(0.0f, std::memory_order_relaxed);
        sl.hand_ik[side].w.store(0.0f, std::memory_order_relaxed);
        sl.hand_ik[side].stamp.store(0.0, std::memory_order_release);
    }
}

void retire_slot(Slot& sl)
{
    clear_hand_ik(sl);
    {
        std::unique_lock lock(sl.frame_mtx);
        sl.last_frame = nullptr;
        sl.last_ch_idx = -1;
    }
    retire(sl.prev.exchange(nullptr, std::memory_order_acq_rel));
    retire(sl.cur.exchange(nullptr, std::memory_order_acq_rel));
}

void free_retired()
{
    // Both retire() (a->retired_at) and get_clip()/preloader (g.clip_used) record wall-clock now_s().
    // Using now_s() here avoids leaking retired Active objects across long game pauses.
    const double now = now_s();
    for (size_t i = 0; i < g.retired.size();) {
        Active* a = g.retired[i];
        if (now - a->retired_at > kFreeAfter && a->in_use.load(std::memory_order_acquire) == 0) {
            delete a;
            g.retired[i] = g.retired.back();
            g.retired.pop_back();
        } else {
            ++i;
        }
    }
    // Keep up to 384 clips cached in RAM (~45 MB covers the entire library) so emote switches never stall on disk I/O
    {
        std::lock_guard lk(g.clips_mtx);
        if (g.clips.size() > 384) {
            for (auto it = g.clips.begin(); it != g.clips.end();) {
                if (g.clips.size() > 384 && now - g.clip_used[it->first] > 300.0) {
                    g.clip_used.erase(it->first);
                    it = g.clips.erase(it);
                } else {
                    ++it;
                }
            }
        }
    }
}

// The song of an imported emote, joined and looped to fit its dance (loop_fix.hpp). Runs on the music loader thread.
float match_to_dance(const std::wstring& wav_path, WavData& intro, WavData& loop, bool& has_intro, bool has_loop, bool& matched)
{
    const size_t end = wav_path.find_last_of(L'\\');
    const size_t start = end == std::wstring::npos || !end ? end : wav_path.find_last_of(L'\\', end - 1);
    if (start == std::wstring::npos)
        return 1.0f;
    const std::wstring name = wav_path.substr(start + 1, end - start - 1);
    Clip clip;
    std::string err;
    for (const std::wstring& dir : g.poses_dirs) {
        if (!clip.load((dir + name + L".vian").c_str(), err)) {
            clip = Clip{};
            continue;
        }
        loopfix::Music m{{intro.fmt, std::move(intro.pcm)}, {loop.fmt, std::move(loop.pcm)}, has_intro, has_loop};
        const float speed = loopfix::Match(m, clip);
        intro.pcm = std::move(m.intro.pcm);
        loop.pcm = std::move(m.loop.pcm);
        loop.loop_begin = m.loop.begin;
        loop.loop_length = m.loop.length;
        has_intro = m.hasIntro;
        matched = clip.loop;
        return speed;
    }
    return 1.0f;
}

std::shared_ptr<const Clip> get_clip(const std::string& name, std::string& err)
{
    const double t = now_s();
    {
        std::lock_guard lk(g.clips_mtx);
        if (auto it = g.clips.find(name); it != g.clips.end()) {
            g.clip_used[name] = t;
            return it->second;
        }
    }
    // Disk I/O + decode run completely outside g.clips_mtx
    auto c = std::make_shared<Clip>();
    for (const std::wstring& dir : g.poses_dirs) {
        const std::wstring path = dir + std::wstring(name.begin(), name.end()) + L".vian";
        err.clear();
        if (c->load(path.c_str(), err)) {
            if (name.compare(0, 3, "fn_") == 0)
                loopfix::FixClip(*c); // before it is shared: other threads only ever see the fixed clip
            std::lock_guard lk(g.clips_mtx);
            auto [it, inserted] = g.clips.emplace(name, c);
            g.clip_used[name] = t;
            return it->second;
        }
        if (err != "file not found")
            return nullptr;
        *c = Clip{};
    }
    return nullptr;
}

DWORD WINAPI clip_preloader_proc(LPVOID)
{
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    int loaded = 0;
    for (const std::wstring& dir : g.poses_dirs) {
        if (g.preload_stop.load(std::memory_order_acquire))
            break;
        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileW((dir + L"*.vian").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE)
            continue;
        do {
            if (g.preload_stop.load(std::memory_order_acquire))
                break;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                continue;
            const std::wstring wname(fd.cFileName);
            if (wname.size() <= 5)
                continue;
            std::string name;
            name.reserve(wname.size() - 5);
            bool ascii_ok = true;
            for (size_t i = 0; i + 5 < wname.size(); ++i) {
                if (wname[i] > 127) {
                    ascii_ok = false;
                    break;
                }
                name.push_back(static_cast<char>(wname[i]));
            }
            if (!ascii_ok || name.empty())
                continue;
            bool exists = false;
            {
                std::lock_guard lk(g.clips_mtx);
                exists = (g.clips.find(name) != g.clips.end());
            }
            if (exists)
                continue;
            auto c = std::make_shared<Clip>();
            std::string err;
            const std::wstring full = dir + wname;
            if (c->load(full.c_str(), err)) {
                std::lock_guard lk(g.clips_mtx);
                if (g.clips.emplace(name, c).second) {
                    g.clip_used[name] = now_s();
                    ++loaded;
                }
            }
            Sleep(1);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    if (!g.preload_stop.load(std::memory_order_acquire))
        g.preload_done_cnt.store(loaded, std::memory_order_release);
    return 0;
}

bool parse_handle(const std::string& hex, uint8_t out[16])
{
    if (hex.size() != 32)
        return false;
    auto nib = [](char c) {
        return c >= '0' && c <= '9' ? c - '0' : (c >= 'a' && c <= 'f' ? c - 'a' + 10 : (c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1));
    };
    for (int i = 0; i < 16; ++i) {
        const int hi = nib(hex[2 * i]), lo = nib(hex[2 * i + 1]);
        if (hi < 0 || lo < 0)
            return false;
        out[i] = static_cast<uint8_t>(hi * 16 + lo);
    }
    return true;
}

Slot* slot_of(const uint8_t handle[16])
{
    for (Slot& sl : g.slots) {
        Active* a = sl.cur.load(std::memory_order_acquire);
        if (a && std::memcmp(a->handle, handle, 16) == 0)
            return &sl;
    }
    return nullptr;
}

void play(const std::string& clip_name, const std::string& hex, bool from_loop, bool sync, bool keep_phase, bool is_player,
          const std::string& sync_clip = {}, bool fixed_facing = false, float blend_s = 0.0f)
{
    for (char c : clip_name)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) {
            plog(VISE_LOG_WARN, "vi-emotes-pose: bad clip name");
            return;
        }
    uint8_t handle[16];
    if (clip_name.empty() || !parse_handle(hex, handle)) {
        plog(VISE_LOG_WARN, "vi-emotes-pose: bad clip name or ped handle");
        return;
    }
    std::string err;
    std::shared_ptr<const Clip> clip = get_clip(clip_name, err);
    if (!clip) {
        plog(VISE_LOG_WARN, "vi-emotes-pose: %s: %s", clip_name.c_str(), err.c_str());
        status(std::string(R"({"cmd":"prepared","ok":"0","ped":")") + hex + R"(","clip":")" + clip_name + R"("})");
        return;
    }
    void* ped = seh_handle_to_entity(g.handle_to_entity, handle);
    void* state = ped ? seh_ped_skeleton(g.ped_skeleton, ped) : nullptr;
    // A synced NPC whose skeleton is not streamed in yet (anim LOD / distance) gets a dormant slot:
    // tick_slot binds it in time with everyone the moment the skeleton appears. Rejecting it made the
    // script fall back to a GTA dance and retry every second, clearing its tasks each time (stuck still).
    const bool dormant_ok = !is_player && sync && is_valid_ptr(ped);
    if (!is_valid_ptr(state) && dormant_ok)
        state = nullptr;
    if (!is_valid_ptr(state) && !dormant_ok) {
        g.dg_reject.fetch_add(1, std::memory_order_relaxed);
        status(std::string(R"({"cmd":"prepared","ok":"0","reason":"no_skel","ped":")") + hex + R"(","clip":")" + clip_name + R"("})");
        return;
    }
    Slot* sl = slot_of(handle);
    if (is_player && sl && sl != &g.slots[0]) {
        retire_slot(*sl);
        sl = nullptr;
    }
    if (!sl) {
        if (is_player) {
            sl = &g.slots[0];
        } else {
            // Reserve slot 0 strictly for the player; synced NPCs use slots 1..kSlots-1.
            const int start_i = sync ? 1 : 0;
            for (int i = start_i; i < kSlots; ++i) {
                Active* cur = g.slots[i].cur.load(std::memory_order_acquire);
                if (!cur) {
                    sl = &g.slots[i];
                    break;
                }
            }
        }
    }
    if (!sl) {
        plog(VISE_LOG_WARN, "vi-emotes-pose: %d peds are already posed", kSlots);
        g.dg_reject.fetch_add(1, std::memory_order_relaxed);
        status(std::string(R"({"cmd":"prepared","ok":"0","reason":"full","ped":")") + hex + R"(","clip":")" + clip_name + R"("})");
        return;
    }

    auto* a = new Active();
    a->clip_ref = clip;
    a->clip = clip.get();
    a->clip_name = clip_name;
    a->fixed_facing = fixed_facing;
    std::memcpy(a->handle, handle, 16);
    a->ped = ped;
    a->state = state;
    a->dormant_t = state ? 0.0 : now_s();
    a->skel_root_bone = seh_bone_index(g.bone_index, ped, joaat("SKEL_ROOT"));
    a->rb_arm[0] = seh_bone_index(g.bone_index, ped, joaat("RB_L_ArmRoll"));
    a->rb_arm[1] = seh_bone_index(g.bone_index, ped, joaat("RB_R_ArmRoll"));
    a->rb_fore[0] = seh_bone_index(g.bone_index, ped, joaat("RB_L_ForeArmRoll"));
    a->rb_fore[1] = seh_bone_index(g.bone_index, ped, joaat("RB_R_ForeArmRoll"));
    a->entry_bone.resize(clip->entries.size());
    int found = 0;
    for (size_t e = 0; e < clip->entries.size(); ++e) {
        int b = seh_bone_index(g.bone_index, ped, clip->entries[e].tag);
        if (b < 0 && clip->entries[e].alt_tag)
            b = seh_bone_index(g.bone_index, ped, clip->entries[e].alt_tag);
        a->entry_bone[e] = b;
        if (b >= 0)
            ++found;
    }
    const double now = anim_now_s();
    a->t_created = now;
    a->t_start = now - (from_loop ? clip->intro_duration() : 0.0);
    a->t_origin = a->t_start;
    Active* old = sl->cur.load(std::memory_order_acquire);
    if (keep_phase && old && old->clip) {
        // 1.0.59: the emote's timeline is (origin, origin_intro). A _move clip is the stand clip's loop with
        // the intro cut off (move frame 0 = stand frame loop_start), so the phase is carried in LOOP time:
        // phase = elapsed - origin_intro. 1.0.58 took elapsed - new_intro, which put stand -> walk of every
        // moving emote with an intro off by the whole intro (Peko Rap 2.37 s: the 0.6 s blend between two
        // unrelated poses = the jerks); walk -> stand was right only because origin_intro = new_intro there.
        const double origin = (old->t_origin > 0.0) ? old->t_origin : old->t_start;
        const double oi = (old->origin_intro >= 0.0) ? old->origin_intro : old->clip->intro_duration();
        a->t_origin = origin;
        a->origin_intro = oi;
        const double elapsed = std::fmax(0.0, now - origin);
        const double new_intro = clip->intro_duration();
        const double new_loop = (clip->frames > clip->loop_start && clip->fps > 0.0f)
                                    ? static_cast<double>(clip->frames - clip->loop_start) / clip->fps
                                    : 0.0;
        if (elapsed < oi) {
            if (std::fabs(new_intro - oi) < 1e-3) {
                a->t_start = origin; // same layout: go on with the intro
            } else {
                // still in the intro and the new clip has none (walking during the intro): the loop starts
                // now, and the timeline is re-anchored so the switch back lands on the same beat
                a->t_start = now - new_intro;
                a->t_origin = now - oi;
            }
        } else {
            const double phase = (new_loop > 1e-4) ? std::fmod(elapsed - oi, new_loop) : 0.0;
            a->t_start = now - (new_intro + phase);
        }
    } else if (sync) {
        // Same timing as another ped already doing this clip (or its _move variant if the player is walking).
        // Group emotes: a partner role (its own clip) takes the timing of the leader's clip, sync_clip.
        const std::string& match_name = sync_clip.empty() ? clip_name : sync_clip;
        const std::string move_name = match_name + "_move";
        Active* move_match = nullptr;
        for (Slot& s2 : g.slots) {
            Active* o = s2.cur.load(std::memory_order_acquire);
            if (!o || o == a || o->t_stop.load() != 0)
                continue;
            if (o->clip_name == match_name) {
                a->t_start = o->t_start;
                a->t_origin = (o->t_origin > 0.0) ? o->t_origin : o->t_start;
                a->origin_intro = (o->origin_intro >= 0.0) ? o->origin_intro : o->clip->intro_duration();
                move_match = nullptr;
                break;
            }
            if (!move_match && o->clip_name == move_name && o->clip)
                move_match = o;
        }
        if (move_match && move_match->clip) {
            const double m_elapsed = std::fmax(0.0, now - move_match->t_start);
            const double m_intro = move_match->clip->intro_duration();
            const double m_loop = (move_match->clip->frames > move_match->clip->loop_start && move_match->clip->fps > 0.0f)
                                      ? static_cast<double>(move_match->clip->frames - move_match->clip->loop_start) / move_match->clip->fps
                                      : 0.0;
            double phase = 0.0;
            if (m_loop > 1e-4)
                phase = (m_elapsed >= m_intro) ? std::fmod(m_elapsed - m_intro, m_loop) : std::fmod(m_elapsed, m_loop);
            const double clip_loop = (clip->frames > clip->loop_start && clip->fps > 0.0f)
                                         ? static_cast<double>(clip->frames - clip->loop_start) / clip->fps
                                         : 0.0;
            if (clip_loop > 1e-4)
                phase = std::fmod(phase, clip_loop);
            a->t_start = now - (clip->intro_duration() + phase);
            a->t_origin = a->t_start;
        }
    }
    if (old) {
        // Inherit standing idle calibration from old so switch is prepared before frame 0
        // (zero height jump, zero 1-frame cloth/expression pop).
        if (old->state == state && old->prep.load(std::memory_order_acquire) == 1 &&
            seh_bone_count(static_cast<const uint8_t*>(state)) == static_cast<int>(old->skel.parent.size())) {
            std::unique_lock lock(old->mtx);
            if (prepare_from_cached(*a, *old))
                a->prep.store(1, std::memory_order_release);
        }
        // blend from the clip the ped is doing now (1.0.56: the script may ask a longer one, e.g. the 0.6 s
        // walk <-> stand switch of moving emotes)
        const float bl = (blend_s > 0.0f) ? std::fmax(0.05f, std::fmin(1.5f, blend_s)) : kBlendSwitch;
        a->blend_in = bl;
        // the old clip stays at full weight while the new one blends in over it, then fades
        if (old->t_stop.load() == 0)
            old->t_stop.store(now + bl, std::memory_order_release);
    }
    const int index = static_cast<int>(sl - g.slots);
    Active* replaced_prev = nullptr;
    {
        std::unique_lock lock(sl->frame_mtx);
        if (old)
            replaced_prev = sl->prev.exchange(old, std::memory_order_acq_rel);
        sl->last_frame = nullptr;
        sl->last_ch_idx = -1;
        clear_hand_ik(*sl);
        sl->cur.store(a, std::memory_order_release);
    }
    if (replaced_prev)
        retire(replaced_prev);
    if (index + 1 > g.slot_hi.load(std::memory_order_relaxed))
        g.slot_hi.store(index + 1, std::memory_order_release);
    if (index == 0)
        plog(VISE_LOG_INFO, "vi-emotes-pose: play %s on slot %d (%u frames, intro %u), %d of %zu bones found", clip_name.c_str(),
             index, clip->frames, clip->loop_start, found, clip->entries.size());
}

void stop_slot(Slot& sl)
{
    clear_hand_ik(sl);
    Active* a = sl.cur.load(std::memory_order_acquire);
    if (a && a->t_stop.load() == 0) {
        a->t_stop.store(anim_now_s(), std::memory_order_release);
        a->t_stop_wall.store(now_s(), std::memory_order_release);
    }
}

void install_input_gate_hooks();
void ensure_input_gate_hooks_installed();
void poll_input_gate_hooks(double dt);
void sync_gate_active_byte();
void reset_pad_bridge_sync();
void poll_pad_bridge(double dt);
void shutdown_pad_bridge();

void VISE_CALL on_event(void*, vise_str_view_t, vise_str_view_t payload)
{
    const std::string_view json(payload.data ? payload.data : "", payload.len);
    const std::string cmd = json_str(json, "cmd");
    if (cmd == "hello") {
        status(std::string(R"({"cmd":"ready","version":"1.0.59","music":"1","prop_tracks":"1","shop":")") +
               (g.last_reported_shop ? "1" : "0") + R"(","in_shop":")" +
               (g.last_reported_in_shop ? "1" : "0") + R"("})");
        reset_pad_bridge_sync();
        return;
    }
    if (cmd == "pause") {
        g.luau_paused.store(json_str(json, "paused") == "1", std::memory_order_release);
        update_effective_pause();
        return;
    }
    if (cmd == "music_play") {
        std::wstring intro_w, loop_w;
        resolve_script_wav(json_str(json, "intro"), intro_w);
        resolve_script_wav(json_str(json, "loop"), loop_w);
        const bool should_loop = json_str(json, "loop_flag") != "0";
        const std::string vs = json_str(json, "vol");
        const float vol = vs.empty() ? 0.55f : std::strtof(vs.c_str(), nullptr);
        if (!g_music.play(intro_w, loop_w, should_loop, vol, g.paused.load(std::memory_order_acquire),
                          json_str(json, "gapless") == "1"))
            status(R"({"cmd":"music_fail"})");
        return;
    }
    if (cmd == "music_vol") {
        const std::string vs = json_str(json, "vol");
        if (!vs.empty())
            g_music.set_volume(std::strtof(vs.c_str(), nullptr));
        // An older vi_emotes.luau sends only `vol`
        MusicPlace place{};
        const std::string ls = json_str(json, "left"), rs = json_str(json, "right");
        const std::string ss = json_str(json, "spread"), cs = json_str(json, "cut");
        if (!ls.empty() && !rs.empty() && !ss.empty() && !cs.empty()) {
            place.left = std::strtof(ls.c_str(), nullptr);
            place.right = std::strtof(rs.c_str(), nullptr);
            place.spread = std::strtof(ss.c_str(), nullptr);
            place.cutoff = std::strtof(cs.c_str(), nullptr);
            g_music.set_place(place);
        }
        return;
    }
    if (cmd == "music_stop") {
        g_music.stop();
        return;
    }
    if (cmd == "scan_peds") {
        if ((!g.ped_grid_ready && !g.ped_pool_ready) || !g.entity_to_handle)
            return;
        void* player_ped = nullptr;
        const std::string phex = json_str(json, "ped");
        uint8_t phandle[16];
        if (!phex.empty() && parse_handle(phex, phandle))
            player_ped = seh_handle_to_entity(g.handle_to_entity, phandle);
        const std::string xs = json_str(json, "x");
        const std::string ys = json_str(json, "y");
        const std::string zs = json_str(json, "z");
        const std::string rs = json_str(json, "r");
        const bool has_pos = !xs.empty() && !ys.empty() && !zs.empty();
        const float cx = has_pos ? std::strtof(xs.c_str(), nullptr) : 0.0f;
        const float cy = has_pos ? std::strtof(ys.c_str(), nullptr) : 0.0f;
        const float cz = has_pos ? std::strtof(zs.c_str(), nullptr) : 0.0f;
        float radius = rs.empty() ? 500.0f : std::strtof(rs.c_str(), nullptr);
        if (!(radius > 1.0f))
            radius = 500.0f;

        std::vector<void*> ordered;
        ordered.reserve(1024);
        int n_grid = 0;
        if (g.ped_grid_ready && has_pos) {
            std::vector<void*> gpeds(1024);
            std::vector<float> gd2(1024);
            n_grid = seh_query_ped_grid(g.base, g.query_ped_grid, cx, cy, cz, radius, gpeds.data(), gd2.data(), 1024);
            std::vector<int> idx(static_cast<size_t>(n_grid));
            for (int i = 0; i < n_grid; ++i)
                idx[static_cast<size_t>(i)] = i;
            std::sort(idx.begin(), idx.end(), [&](int a, int b) { return gd2[static_cast<size_t>(a)] < gd2[static_cast<size_t>(b)]; });
            for (int i : idx)
                ordered.push_back(gpeds[static_cast<size_t>(i)]);
        }
        int n_pool = 0;
        if (g.ped_pool_ready && player_ped) {
            std::vector<void*> ppeds(1024);
            n_pool = seh_scan_entity_ped_pool(g.base, player_ped, ppeds.data(), 1024);
            for (int i = 0; i < n_pool; ++i)
                ordered.push_back(ppeds[static_cast<size_t>(i)]);
        }

        // Deduplicate pointers (closest grid hits first) and convert live peds to script handles.
        // Return up to 768 handles so driving peds in g_EntityPools never crowd out on-foot NPCs.
        constexpr int kMaxScanHandles = 768;
        std::unordered_set<void*> seen;
        seen.reserve(ordered.size() * 2u + 16u);
        std::vector<uint8_t> handles;
        handles.reserve(static_cast<size_t>(kMaxScanHandles) * 16u);
        int total = 0;
        for (void* p : ordered) {
            if (!p || p == player_ped)
                continue;
            if (!seen.insert(p).second)
                continue;
            uint8_t h[16];
            if (seh_entity_to_handle(g.entity_to_handle, p, h) && seh_handle_to_entity(g.handle_to_entity, h) == p) {
                handles.insert(handles.end(), h, h + 16);
                ++total;
                if (total >= kMaxScanHandles)
                    break;
            }
        }
        if (total != g.last_scan_total) {
            g.last_scan_total = total;
            plog(VISE_LOG_INFO, "vi-emotes-pose: scan_peds: grid=%d pool=%d total=%d", n_grid, n_pool, total);
        }
        if (total == 0) {
            status(R"({"cmd":"peds","first":"1","list":""})");
            return;
        }
        constexpr int kChunk = 48;
        for (int off = 0; off < total; off += kChunk) {
            const int end = (off + kChunk < total) ? (off + kChunk) : total;
            std::string json_out = (off == 0) ? R"({"cmd":"peds","first":"1","list":")"
                                              : R"({"cmd":"peds","first":"0","list":")";
            json_out.reserve(48 + static_cast<size_t>(end - off) * 33u);
            for (int i = off; i < end; ++i) {
                if (i > off)
                    json_out.push_back(',');
                json_out += hex_of(handles.data() + static_cast<size_t>(i) * 16u);
            }
            json_out += R"("})";
            status(json_out);
        }
        return;
    }
    if (cmd == "wheel") {
        const bool open = json_str(json, "open") == "1";
        if (open) {
            ensure_input_gate_hooks_installed();
            g.wheel_hold.store(true, std::memory_order_release);
            g.wheel_open.store(true, std::memory_order_release);
        } else {
            const bool hold = json_str(json, "hold") == "1";
            g.wheel_open.store(false, std::memory_order_release);
            g.wheel_hold.store(hold, std::memory_order_release);
            g.wheel_lock_until_ms.store(GetTickCount64() + 350u, std::memory_order_release);
        }
        sync_gate_active_byte();
        g.wheel_accum.store(0, std::memory_order_relaxed);
        g.mouse_dx.store(0, std::memory_order_relaxed);
        g.mouse_dy.store(0, std::memory_order_relaxed);
        g.mouse_lmb.store(0, std::memory_order_relaxed);
        g.mouse_rmb.store(0, std::memory_order_relaxed);
        g.ll_need_reset.store(true, std::memory_order_release);
        return;
    }
    if (cmd == "wheel_lock") {
        const bool hold = json_str(json, "hold") == "1";
        g.wheel_hold.store(hold, std::memory_order_release);
        if (!hold)
            g.wheel_lock_until_ms.store(GetTickCount64() + 200u, std::memory_order_release);
        sync_gate_active_byte();
        return;
    }
    if (cmd == "rate") {
        const std::string hex = json_str(json, "ped");
        const std::string rs = json_str(json, "rate");
        uint8_t handle[16];
        if (!hex.empty() && !rs.empty() && parse_handle(hex, handle)) {
            if (Slot* sl = slot_of(handle)) {
                if (Active* cur = sl->cur.load(std::memory_order_acquire)) {
                    const float r = std::strtof(rs.c_str(), nullptr);
                    if (r > 0.0f && r == r)
                        cur->rate.store(std::fmax(0.25f, std::fmin(2.20f, r)), std::memory_order_relaxed);
                }
            }
        }
        return;
    }
    if (cmd == "prop_ground") {
        uint8_t handle[16];
        const std::string text=json_str(json,"ground");char* end=nullptr;
        const float ground=std::strtof(text.c_str(),&end);
        if (!parse_handle(json_str(json,"ped"),handle) || text.empty() || !end || *end ||
            !std::isfinite(ground) || ground < -3.0f || ground > 0.0f)return;
        Slot* slot=slot_of(handle);Active* active=slot?slot->cur.load(std::memory_order_acquire):nullptr;
        if (active && active->clip && active->clip_name==json_str(json,"clip") && !active->clip->prop_contact.empty())
            active->prop_ground.store(ground,std::memory_order_relaxed);
        return;
    }
    if (cmd == "prop_reference") {
        const std::string hex = json_str(json, "ped");
        const std::string tag_text = json_str(json, "tag");
        uint8_t handle[16];
        if (!parse_handle(hex, handle) || tag_text.empty())
            return;
        char* end = nullptr;
        const unsigned long long tag_value = std::strtoull(tag_text.c_str(), &end, 10);
        if (!end || *end || tag_value > UINT32_MAX)
            return;
        Slot* sl = slot_of(handle);
        Active* a = sl ? sl->cur.load(std::memory_order_acquire) : nullptr;
        if (!a || a->prep.load(std::memory_order_acquire) != 1 || !a->clip ||
            a->clip_name != json_str(json, "clip"))
            return;
        // A prop's source bone frame must be calibrated to this ped's actual
        // bone convention. Never copy a player's cached rotation onto NPCs.
        std::unique_lock<std::mutex> lock(a->mtx, std::try_to_lock);
        if (!lock.owns_lock() || a->finished.load(std::memory_order_acquire))
            return;
        for (size_t e = 0; e < a->clip->entries.size(); ++e) {
            if (a->clip->entries[e].tag != static_cast<uint32_t>(tag_value) ||
                e >= a->rt.axis_fix.size() || e >= a->skel.entry_bone.size() || a->skel.entry_bone[e] < 0)
                continue;
            const Q q = qnorm(a->rt.axis_fix[e]);
            char response[640];
            std::snprintf(response, sizeof(response),
                "{\"cmd\":\"prop_reference\",\"ped\":\"%s\",\"clip\":\"%s\",\"tag\":\"%u\","
                "\"qx\":\"%.9g\",\"qy\":\"%.9g\",\"qz\":\"%.9g\",\"qw\":\"%.9g\","
                "\"elapsed\":\"%.9g\",\"rate\":\"%.9g\",\"scale\":\"%.9g\","
                "\"fps\":\"%.9g\",\"frames\":\"%u\",\"loop_start\":\"%u\",\"loop_blend\":\"%.9g\",\"loop\":\"%d\",\"prop_contact\":\"%d\"}",
                hex.c_str(), a->clip_name.c_str(), static_cast<uint32_t>(tag_value), q.x, q.y, q.z, q.w,
                a->clip->file_frame(static_cast<float>(a->anim_t)) / a->clip->fps, a->rate.load(std::memory_order_relaxed), a->rt.scale,
                a->clip->fps, a->clip->frames, a->clip->loop_start, a->clip->loop_blend, a->clip->loop ? 1 : 0,
                a->clip->prop_contact.empty()?0:1);
            lock.unlock();
            status(response);
            return;
        }
        return;
    }
    if (cmd == "hand_ik") {
        const std::string hex = json_str(json, "ped");
        const std::string side_s = json_str(json, "side");
        uint8_t handle[16];
        if (!hex.empty() && parse_handle(hex, handle)) {
            if (Slot* sl = slot_of(handle)) {
                const std::string xs = json_str(json, "dx");
                const std::string ys = json_str(json, "dy");
                const std::string zs = json_str(json, "dz");
                const std::string ws = json_str(json, "w");
                const float dx = xs.empty() ? 0.0f : std::strtof(xs.c_str(), nullptr);
                const float dy = ys.empty() ? 0.0f : std::strtof(ys.c_str(), nullptr);
                const float dz = zs.empty() ? 0.0f : std::strtof(zs.c_str(), nullptr);
                const float wv = ws.empty() ? 0.0f : std::strtof(ws.c_str(), nullptr);
                const double ts = anim_now_s();
                auto set_side = [&](int sidx) {
                    HandIKSlot& ik = sl->hand_ik[sidx];
                    if (dx == dx && dy == dy && dz == dz && wv == wv) {
                        ik.dx.store(std::fmax(-0.38f, std::fmin(0.38f, dx)), std::memory_order_relaxed);
                        ik.dy.store(std::fmax(-0.38f, std::fmin(0.38f, dy)), std::memory_order_relaxed);
                        ik.dz.store(std::fmax(-0.38f, std::fmin(0.38f, dz)), std::memory_order_relaxed);
                        ik.w.store(std::fmax(0.0f, std::fmin(1.0f, wv)), std::memory_order_relaxed);
                        ik.stamp.store(ts, std::memory_order_release);
                    }
                };
                if (side_s == "L" || side_s == "l") {
                    set_side(0);
                } else if (side_s == "R" || side_s == "r") {
                    set_side(1);
                } else {
                    set_side(0);
                    set_side(1);
                }
            }
        }
        return;
    }
    if (cmd == "preload") {
        // Background clip_preloader_proc already caches every .vian file off-thread with zero tick hitch;
        // simply touch timestamps for already-cached names without blocking on synchronous disk I/O.
        const std::string list = json_str(json, "clips");
        if (list.empty())
            return;
        const double t = now_s();
        std::lock_guard lk(g.clips_mtx);
        size_t pos = 0;
        while (pos < list.size()) {
            const size_t comma = list.find(',', pos);
            const std::string name = list.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
            if (!name.empty() && g.clips.find(name) != g.clips.end())
                g.clip_used[name] = t;
            if (comma == std::string::npos)
                break;
            pos = comma + 1;
        }
        return;
    }
    if (cmd == "probe_contact") {
        const std::string req = json_str(json, "req");
        const std::string hex_a = json_str(json, "ped_a");
        const std::string hex_b = json_str(json, "ped_b");
        const std::string bone_a = json_str(json, "bone_a");
        const std::string bone_b = json_str(json, "bone_b");
        const std::string ts = json_str(json, "t");
        const std::string t0s = json_str(json, "t0");
        const std::string t1s = json_str(json, "t1");
        const std::string ns = json_str(json, "n");
        uint8_t ha[16], hb[16];
        if (req.empty() || !parse_handle(hex_a, ha) || !parse_handle(hex_b, hb) || bone_a.empty() || bone_b.empty())
            return;
        const float t_single = ts.empty() ? 0.0f : std::strtof(ts.c_str(), nullptr);
        const float t0 = t0s.empty() ? t_single : std::strtof(t0s.c_str(), nullptr);
        const float t1 = t1s.empty() ? t0 : std::strtof(t1s.c_str(), nullptr);
        const int n_req = ns.empty() ? 1 : std::clamp(static_cast<int>(std::strtol(ns.c_str(), nullptr, 10)), 1, 8);
        Slot* sa = slot_of(ha);
        Slot* sb = slot_of(hb);
        Active* aa = sa ? sa->cur.load(std::memory_order_acquire) : nullptr;
        Active* ab = sb ? sb->cur.load(std::memory_order_acquire) : nullptr;
        if (!aa || !ab || !aa->clip || !ab->clip ||
            aa->prep.load(std::memory_order_acquire) != 1 || ab->prep.load(std::memory_order_acquire) != 1) {
            status(std::string(R"({"cmd":"probe_result","req":")") + req + R"(","ready":"0"})");
            return;
        }
        auto side_of = [](const std::string& bn) -> int {
            if (bn.find("_L_") != std::string::npos)
                return 0;
            if (bn.find("_R_") != std::string::npos)
                return 1;
            return -1;
        };
        const int side_a = side_of(bone_a);
        const int side_b = side_of(bone_b);
        void* pa = seh_handle_to_entity(g.handle_to_entity, ha);
        void* pb = seh_handle_to_entity(g.handle_to_entity, hb);
        const int idx_a = pa ? seh_bone_index(g.bone_index, pa, joaat(bone_a.c_str())) : -1;
        const int idx_b = pb ? seh_bone_index(g.bone_index, pb, joaat(bone_b.c_str())) : -1;
        if (idx_a < 0 || idx_b < 0) {
            status(std::string(R"({"cmd":"probe_result","req":")") + req + R"(","ready":"0","err":"bone"})");
            return;
        }
        float rmin_a = 0.0f, rmax_a = 0.0f, rmin_b = 0.0f, rmax_b = 0.0f;
        bool reach_a = false, reach_b = false;
        int skel_a = 0, skel_b = 0;
        std::string pts;
        pts.reserve(static_cast<size_t>(n_req) * 192);
        V3 first_a{}, first_b{};
        for (int k = 0; k < n_req; ++k) {
            const float u = (n_req > 1) ? (static_cast<float>(k) / static_cast<float>(n_req - 1)) : 0.0f;
            const float tk = t0 + (t1 - t0) * u;
            V3 pos_a{}, pos_b{}, sh_a{}, sh_b{}, wr_a{}, wr_b{};
            bool ok_a = false, ok_b = false;
            {
                std::unique_lock lk(aa->mtx);
                if (k == 0) {
                    skel_a = aa->rt.bones;
                    reach_a = aa->rt.probe_arm_reach(aa->skel, side_a, rmin_a, rmax_a);
                }
                ok_a = aa->rt.probe_bone_pos(*aa->clip, aa->skel, idx_a, tk, pos_a, side_a, &sh_a, &wr_a);
            }
            {
                std::unique_lock lk(ab->mtx);
                if (k == 0) {
                    skel_b = ab->rt.bones;
                    reach_b = ab->rt.probe_arm_reach(ab->skel, side_b, rmin_b, rmax_b);
                }
                ok_b = ab->rt.probe_bone_pos(*ab->clip, ab->skel, idx_b, tk, pos_b, side_b, &sh_b, &wr_b);
            }
            if (!ok_a || !ok_b) {
                status(std::string(R"({"cmd":"probe_result","req":")") + req + R"(","ready":"0","err":"bone"})");
                return;
            }
            if (k == 0) {
                first_a = pos_a;
                first_b = pos_b;
            } else {
                pts.push_back(';');
            }
            char item[240];
            std::snprintf(item, sizeof(item),
                          "%.3f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f",
                          tk, pos_a.x, pos_a.y, pos_a.z, pos_b.x, pos_b.y, pos_b.z,
                          sh_a.x, sh_a.y, sh_a.z, sh_b.x, sh_b.y, sh_b.z,
                          wr_a.x, wr_a.y, wr_a.z, wr_b.x, wr_b.y, wr_b.z);
            pts += item;
        }
        char buf[3072];
        std::snprintf(
            buf, sizeof(buf),
            R"({"cmd":"probe_result","req":"%s","ready":"1","n":"%d","sa":"%d","sb":"%d","ax":"%.4f","ay":"%.4f","az":"%.4f","bx":"%.4f","by":"%.4f","bz":"%.4f","ra":"%.4f,%.4f","rb":"%.4f,%.4f","pts":"%s"})",
            req.c_str(), n_req, skel_a, skel_b, first_a.x, first_a.y, first_a.z, first_b.x, first_b.y, first_b.z,
            reach_a ? rmin_a : 0.0f, reach_a ? rmax_a : 0.0f, reach_b ? rmin_b : 0.0f, reach_b ? rmax_b : 0.0f,
            pts.c_str());
        status(buf);
        return;
    }
    if (cmd == "play") {
        const std::string hex = json_str(json, "ped");
        const bool is_sync = json_str(json, "sync") == "1";
        const bool is_player = (json_str(json, "player") == "1") || !is_sync;
        uint8_t handle[16];
        if (is_player)
            load_arm_config();
        if (is_player && parse_handle(hex, handle)) {
            g.luau_paused.store(false, std::memory_order_release);
            poll_engine_pause();
            update_effective_pause();
        }
        const std::string sync_clip = json_str(json, "sync_clip");
        bool sync_clip_ok = true;
        for (char c : sync_clip)
            if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
                sync_clip_ok = false;
        const std::string blend_str = json_str(json, "blend");
        const float blend_s = blend_str.empty() ? 0.0f : std::strtof(blend_str.c_str(), nullptr);
        play(json_str(json, "clip"), hex, json_str(json, "loop") == "1", is_sync,
             json_str(json, "keep_phase") == "1", is_player, sync_clip_ok ? sync_clip : std::string(),
             json_str(json, "fixed_facing") == "1", blend_s == blend_s ? blend_s : 0.0f);
    } else if (cmd == "stop") {
        const std::string hex = json_str(json, "ped");
        uint8_t handle[16];
        if (!hex.empty() && parse_handle(hex, handle)) {
            if (Slot* sl = slot_of(handle))
                stop_slot(*sl);
        } else {
            g.luau_paused.store(false, std::memory_order_release);
            poll_engine_pause();
            update_effective_pause();
            for (Slot& sl : g.slots)
                stop_slot(sl);
        }
    }
}

void tick_slot(Slot& sl, int index, bool& logged)
{
    const double anow = anim_now_s();
    const double wnow = now_s();
    Active* prev = sl.prev.load(std::memory_order_acquire);
    if (prev && (prev->finished.load() || (prev->t_stop.load() > 0 && anow - prev->t_stop.load() > 2.0) ||
                 (prev->t_stop_wall.load() > 0 && wnow - prev->t_stop_wall.load() > 1.5)))
        retire(sl.prev.exchange(nullptr, std::memory_order_acq_rel));
    Active* a = sl.cur.load(std::memory_order_acquire);
    if (!a)
        return;
    if (a->finished.load(std::memory_order_acquire) || (a->t_stop.load() > 0 && anow - a->t_stop.load() > 2.0) ||
        (a->t_stop_wall.load() > 0 && wnow - a->t_stop_wall.load() > 1.5)) {
        retire_slot(sl); // done, or the ped is no longer posed (gone, in a car...)
        if (index == 0)
            plog(VISE_LOG_INFO, "vi-emotes-pose: stopped");
        return;
    }
    // The ped can change its skeleton on LOD upgrade/downgrade or lose it when streamed out.
    // If a new valid skeleton exists while still playing, rebind seamlessly in-sync instead of
    // dropping the NPC into a frozen stand-still state.
    void* ped = seh_handle_to_entity(g.handle_to_entity, a->handle);
    void* st = ped ? seh_ped_skeleton(g.ped_skeleton, ped) : nullptr;
    if (!is_valid_ptr(st))
        st = nullptr;
    // NEVER keep posing a.state when the handle no longer resolves: a despawned ped's skeleton is freed
    // and its memory reused, and writing poses into it corrupts the heap (1.0.21 crash, no log line).
    // An unresolved handle goes dormant below (state == nullptr never matches a job).
    const bool dormant = a->state == nullptr;
    const int live_bones = is_valid_ptr(st) ? seh_bone_count(static_cast<const uint8_t*>(st)) : -1;
    const bool layout_changed = a->prep.load(std::memory_order_acquire) == 1 && live_bones > 0 &&
                                live_bones != static_cast<int>(a->skel.parent.size());
    if (st != a->state || layout_changed) {
        const bool stopping = a->t_stop.load(std::memory_order_acquire) > 0;
        // Skeleton gone (anim LOD drop / streamed out), or the handle briefly not resolving to a ped
        // while the player moves (LOD swap): keep the slot, dormant and in sync, instead of `lost`
        // (which dropped NPCs to a GTA dance and re-recruited them a second later). A ped that is
        // really gone is released by the script (it checks DOES_ENTITY_EXIST every pass); past
        // kDormantMax the slot reports `lost` anyway.
        if (!stopping && index > 0 && !st && a->clip_ref &&
            (!dormant || wnow - a->dormant_t < kDormantMax)) {
            if (!dormant) {
                auto* nb = new Active();
                nb->clip_ref = a->clip_ref;
                nb->clip = a->clip;
                nb->clip_name = a->clip_name;
                nb->fixed_facing = a->fixed_facing;
                std::memcpy(nb->handle, a->handle, 16);
                nb->ped = is_valid_ptr(ped) ? ped : nullptr;
                nb->state = nullptr;
                nb->dormant_t = wnow;
                nb->t_start = a->t_start;
                nb->t_origin = a->t_origin;
                nb->origin_intro = a->origin_intro;
                nb->t_created = anow;
                nb->blend_in = 0.08f;
                {
                    std::unique_lock lock(sl.frame_mtx);
                    sl.last_frame = nullptr;
                    sl.last_ch_idx = -1;
                }
                retire(sl.prev.exchange(nullptr, std::memory_order_acq_rel));
                retire(sl.cur.exchange(nb, std::memory_order_acq_rel));
                g.dg_dormant.fetch_add(1, std::memory_order_relaxed);
            }
            return;
        }
        if (!stopping && is_valid_ptr(ped) && is_valid_ptr(st) && live_bones > 0 && live_bones <= kMaxBones && a->clip_ref) {
            auto* nb = new Active();
            nb->clip_ref = a->clip_ref;
            nb->clip = a->clip;
            nb->clip_name = a->clip_name;
            nb->fixed_facing = a->fixed_facing;
            std::memcpy(nb->handle, a->handle, 16);
            nb->ped = ped;
            nb->state = st;
            nb->skel_root_bone = seh_bone_index(g.bone_index, ped, joaat("SKEL_ROOT"));
            nb->rb_arm[0] = seh_bone_index(g.bone_index, ped, joaat("RB_L_ArmRoll"));
            nb->rb_arm[1] = seh_bone_index(g.bone_index, ped, joaat("RB_R_ArmRoll"));
            nb->rb_fore[0] = seh_bone_index(g.bone_index, ped, joaat("RB_L_ForeArmRoll"));
            nb->rb_fore[1] = seh_bone_index(g.bone_index, ped, joaat("RB_R_ForeArmRoll"));
            nb->entry_bone.resize(nb->clip->entries.size());
            for (size_t e = 0; e < nb->clip->entries.size(); ++e) {
                int b = seh_bone_index(g.bone_index, ped, nb->clip->entries[e].tag);
                if (b < 0 && nb->clip->entries[e].alt_tag)
                    b = seh_bone_index(g.bone_index, ped, nb->clip->entries[e].alt_tag);
                nb->entry_bone[e] = b;
            }
            nb->t_start = a->t_start;
            nb->t_origin = a->t_origin;
            nb->origin_intro = a->origin_intro;
            nb->t_created = anow;
            nb->blend_in = 0.08f;
            {
                std::unique_lock lock(sl.frame_mtx);
                sl.last_frame = nullptr;
                sl.last_ch_idx = -1;
            }
            retire(sl.prev.exchange(nullptr, std::memory_order_acq_rel));
            retire(sl.cur.exchange(nb, std::memory_order_acq_rel));
            if (index > 0)
                g.dg_rebind.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        const std::string lost_hex = hex_of(a->handle);
        const std::string lost_clip = a->clip_name;
        if (index == 0)
            plog(VISE_LOG_INFO, "vi-emotes-pose: the ped's skeleton changed, stopping");
        retire_slot(sl);
        if (!stopping && index > 0) {
            g.dg_lost.fetch_add(1, std::memory_order_relaxed);
            status(std::string(R"({"cmd":"lost","ped":")") + lost_hex + R"(","clip":")" + lost_clip + R"("})");
        }
        return;
    }
    if (dormant) {
        // still waiting for a skeleton: past kDormantMax let the script fall back to a GTA dance
        if (index > 0 && a->t_stop.load(std::memory_order_acquire) == 0 && wnow - a->dormant_t >= kDormantMax) {
            const std::string lost_hex = hex_of(a->handle);
            const std::string lost_clip = a->clip_name;
            retire_slot(sl);
            g.dg_lost.fetch_add(1, std::memory_order_relaxed);
            status(std::string(R"({"cmd":"lost","ped":")") + lost_hex + R"(","clip":")" + lost_clip + R"("})");
        }
        return;
    }
    const int prep_val = a->prep.load(std::memory_order_acquire);
    const double age = anow - a->t_created;
    {
        const int c = a->calls.load(std::memory_order_relaxed);
        if (c != a->dg_calls) {
            a->dg_calls = c;
            a->dg_prog_t = wnow;
        }
        const int sn = a->seen.load(std::memory_order_relaxed);
        if (sn != a->dg_seen) {
            a->dg_seen = sn;
            a->dg_seen_t = wnow;
        }
    }
    // Stale recovery: an NPC slot whose pose the game evaluates but that we no longer pose (e.g. the
    // same skeleton object was re-filled with another bone count on a crowd -> near LOD switch, so
    // every pass bails), or that has not been posed for 1.5 s: re-arm it - a fresh Active, prepared
    // from scratch against the skeleton the ped has NOW, same t_start (stays in time with everyone).
    if (index > 0 && a->t_stop.load(std::memory_order_acquire) == 0 && is_valid_ptr(ped) && st && a->clip_ref) {
        bool rearm = false;
        bool by_bc = false;
        if (prep_val == 1) {
            std::unique_lock lk(a->mtx, std::try_to_lock);
            if (lk.owns_lock()) {
                const int bc = seh_bone_count(static_cast<const uint8_t*>(st));
                if (bc > 0 && bc != static_cast<int>(a->skel.parent.size()))
                    rearm = by_bc = true;
            }
        }
        const bool stale = (a->calls.load(std::memory_order_relaxed) > 0) ? (wnow - a->dg_prog_t > 1.5) : (age > 3.0);
        if (stale && prep_val >= 0)
            rearm = true;
        if (rearm && (by_bc || wnow - sl.rearm_t > 3.0)) {
            sl.rearm_t = wnow;
            auto* nb = new Active();
            nb->clip_ref = a->clip_ref;
            nb->clip = a->clip;
            nb->clip_name = a->clip_name;
            nb->fixed_facing = a->fixed_facing;
            std::memcpy(nb->handle, a->handle, 16);
            nb->ped = ped;
            nb->state = st;
            nb->skel_root_bone = seh_bone_index(g.bone_index, ped, joaat("SKEL_ROOT"));
            nb->rb_arm[0] = seh_bone_index(g.bone_index, ped, joaat("RB_L_ArmRoll"));
            nb->rb_arm[1] = seh_bone_index(g.bone_index, ped, joaat("RB_R_ArmRoll"));
            nb->rb_fore[0] = seh_bone_index(g.bone_index, ped, joaat("RB_L_ForeArmRoll"));
            nb->rb_fore[1] = seh_bone_index(g.bone_index, ped, joaat("RB_R_ForeArmRoll"));
            nb->entry_bone.resize(nb->clip->entries.size());
            for (size_t e = 0; e < nb->clip->entries.size(); ++e) {
                int b = seh_bone_index(g.bone_index, ped, nb->clip->entries[e].tag);
                if (b < 0 && nb->clip->entries[e].alt_tag)
                    b = seh_bone_index(g.bone_index, ped, nb->clip->entries[e].alt_tag);
                nb->entry_bone[e] = b;
            }
            nb->t_start = a->t_start;
            nb->t_origin = a->t_origin;
            nb->origin_intro = a->origin_intro;
            nb->t_created = anow;
            nb->blend_in = 0.08f;
            nb->dg_prog_t = wnow; // give the new one its own 1.5 s before it can count as stale
            {
                std::unique_lock lock(sl.frame_mtx);
                sl.last_frame = nullptr;
                sl.last_ch_idx = -1;
            }
            retire(sl.prev.exchange(nullptr, std::memory_order_acq_rel));
            retire(sl.cur.exchange(nb, std::memory_order_acq_rel));
            g.dg_rearm.fetch_add(1, std::memory_order_relaxed);
            if (by_bc)
                g.dg_rearm_bc.fetch_add(1, std::memory_order_relaxed);
            return;
        }
    }
    if (!a->reported.load() && (a->calls.load() > 0 || a->cloth_calls.load() > 0 || a->expr_calls.load() > 0 || (index == 0 && age > 1.5))) {
        std::unique_lock lock(a->mtx, std::try_to_lock);
        const bool has_tracks = a->pose_applied.load(std::memory_order_acquire);
        if (lock.owns_lock() && (a->prep.load(std::memory_order_relaxed) < 0 ||
                               (a->prep.load(std::memory_order_relaxed) == 1 && has_tracks))) {
            const int pv = a->prep.load(std::memory_order_relaxed);
            a->reported = true;
            if (index == 0 || pv != 1)
                plog(pv == 1 ? VISE_LOG_INFO : VISE_LOG_WARN, "vi-emotes-pose: slot %d: %s", index, a->note.c_str());
            status(std::string(R"({"cmd":"prepared","ok":")") + (pv == 1 ? "1" : "0") + R"(","ped":")" +
                   hex_of(a->handle) + R"(","clip":")" + a->clip_name + R"("})");
        } else if (lock.owns_lock() && age > 1.5 && (prep_val == 0 || !has_tracks)) {
            // A request is not proof of playback. Let Lua run a live fallback and retry
            // culled/unwritable NPCs instead of locking them in TASK_STAND_STILL forever.
            a->reported = true;
            if (index == 0)
                plog(VISE_LOG_WARN, "vi-emotes-pose: slot %d: no usable pose tracks for this skeleton", index);
            const char* reason = prep_val == 0 ? "no_pass" : "no_tracks";
            status(std::string(R"({"cmd":"prepared","ok":"0","reason":")") + reason + R"(","ped":")" + hex_of(a->handle) +
                   R"(","clip":")" + a->clip_name + R"("})");
        }
    }
    if (index == 0 && a->diff_ready.load(std::memory_order_acquire)) {
        std::unique_lock lock(a->mtx, std::try_to_lock);
        if (lock.owns_lock() && a->diff_ready.exchange(false, std::memory_order_acq_rel)) {
            plog(VISE_LOG_INFO, "vi-emotes-pose: %s: loop_diff %s", a->clip_name.c_str(), a->diff_report.c_str());
        }
    }
    if (!logged && g.log_t >= 5.0 && prep_val == 1) {
        logged = true;
        int busy = 0;
        for (Slot& s2 : g.slots)
            if (s2.cur.load())
                ++busy;
        const int npc_c = g.npc_cloth_hits.exchange(0, std::memory_order_relaxed);
        const int d24 = g.cloth_d2_4.exchange(0, std::memory_order_relaxed);
        const int smiss = g.cloth_sig_miss.exchange(0, std::memory_order_relaxed);
        const int crst = g.cloth_resets.exchange(0, std::memory_order_relaxed);
        plog(VISE_LOG_INFO, "vi-emotes-pose: %s: %d poses, %d expr, %d cloth, %d rot + %d pos written, %d without track, %d shared; %d peds posed (npc_cloth=%d d2_4=%d sig_miss=%d crst=%d mt_hlp=%.1fd/%.1fmm/s%.2f)",
             a->clip_name.c_str(), a->calls.load(), a->expr_calls.load(), a->cloth_calls.load(), a->written.load(), a->pos_written.load(),
             a->no_track.load(), a->shared.load(), busy, npc_c, d24, smiss, crst,
             a->mt_hlp_deg.load(std::memory_order_relaxed), a->mt_hlp_mm.load(std::memory_order_relaxed),
             a->mt_hlp_scl.load(std::memory_order_relaxed));
    }
}

void VISE_CALL on_tick(void*, double dt)
{
    poll_engine_pause();
    const double rdt = g.last_resume_dt.exchange(-1.0, std::memory_order_acq_rel);
    if (rdt >= 0.0) {
        plog(VISE_LOG_INFO, "vi-emotes-pose: resumed (paused %.2fs, flags=0x%X)", rdt,
             g.last_pause_flags.load(std::memory_order_relaxed));
    }
    const bool eff_p = g.paused.load(std::memory_order_acquire);
    if (eff_p != g.last_reported_paused) {
        g.last_reported_paused = eff_p;
        if (eff_p)
            plog(VISE_LOG_INFO, "vi-emotes-pose: paused (flags=0x%X)",
                 g.last_pause_flags.load(std::memory_order_relaxed));
        status(eff_p ? R"({"cmd":"paused","value":"1"})" : R"({"cmd":"paused","value":"0"})");
    }
    // Log background clip preload completion once on the tick thread
    const int preloaded = g.preload_done_cnt.exchange(-1, std::memory_order_acq_rel);
    if (preloaded > 0) {
        size_t total_cached = 0;
        {
            std::lock_guard lk(g.clips_mtx);
            total_cached = g.clips.size();
        }
        plog(VISE_LOG_INFO, "vi-emotes-pose: background preloaded %d clip(s) into RAM cache (%zu total)",
             preloaded, total_cached);
    }
    // Poll native GTA VI shop menu state (MISC::_ON_SHOP_MENU_TOGGLED) separately from shop interior presence (g_CurrentShopHash).
    // Walking freely inside a shop sets in_shop=1 with shop_ui=0 so the emote wheel remains usable until browsing/buying.
    {
        uint32_t shop_hash = 0xFFFFFFFFu;
        if (g.shop_hash_ready && g.base)
            shop_hash = *reinterpret_cast<const volatile uint32_t*>(g.base + kCurrentShopHashRva);
        const bool in_shop = (shop_hash != 0xFFFFFFFFu && shop_hash != 0u);
        // Clear any stale shop_menu_open if the player left the shop interior (e.g. teleport/death/save load)
        if (g.last_reported_in_shop && !in_shop)
            g.shop_menu_open.store(false, std::memory_order_release);
        const bool shop_tog = g.shop_menu_open.load(std::memory_order_acquire);
        if (shop_tog != g.last_reported_shop || in_shop != g.last_reported_in_shop) {
            g.last_reported_shop = shop_tog;
            g.last_reported_in_shop = in_shop;
            plog(VISE_LOG_INFO, "vi-emotes-pose: shop_ui=%d in_shop=%d (hash=0x%08X)",
                 shop_tog ? 1 : 0, in_shop ? 1 : 0, shop_hash);
            status(std::string(R"({"cmd":"shop_ui","open":")") + (shop_tog ? "1" : "0") +
                   R"(","in_shop":")" + (in_shop ? "1" : "0") + R"("})");
        }
        if (g.ui_state_ready && g.base) {
            const uint8_t* mgr = *reinterpret_cast<const uint8_t* const volatile*>(g.base + kUiStateMgrPtrRva);
            if (is_valid_ptr(mgr)) {
                const uint32_t us = *reinterpret_cast<const volatile uint32_t*>(mgr + 0x3128u);
                const uint32_t sh = *reinterpret_cast<const volatile uint32_t*>(mgr + 0x311Cu);
                if (us != g.last_ui_state || sh != g.last_script_ui_hash) {
                    g.last_ui_state = us;
                    g.last_script_ui_hash = sh;
                    plog(VISE_LOG_INFO, "vi-emotes-pose: ui_state=0x%X script_ui=0x%08X", us, sh);
                }
            }
        }
    }
    g_music.tick();
    if (!g.wheel_open.load(std::memory_order_relaxed)) {
        g.wheel_accum.store(0, std::memory_order_relaxed);
        g.mouse_dx.store(0, std::memory_order_relaxed);
        g.mouse_dy.store(0, std::memory_order_relaxed);
        g.mouse_lmb.store(0, std::memory_order_relaxed);
        g.mouse_rmb.store(0, std::memory_order_relaxed);
    } else {
        const int cur = g.wheel_accum.load(std::memory_order_acquire);
        const int notches = cur / WHEEL_DELTA;
        if (notches != 0) {
            g.wheel_accum.fetch_sub(notches * WHEEL_DELTA, std::memory_order_acq_rel);
            status(std::string(R"({"cmd":"wheel","delta":")") + std::to_string(notches) + R"("})");
        }
        const uint32_t src_mask = g.mouse_src_mask.load(std::memory_order_relaxed);
        if (src_mask != g.mouse_src_logged) {
            g.mouse_src_logged = src_mask;
            plog(VISE_LOG_INFO, "vi-emotes-pose: wheel mouse active (raw=%d rawbuf=%d ll=%d)",
                 (src_mask & 1u) ? 1 : 0, (src_mask & 2u) ? 1 : 0, (src_mask & 4u) ? 1 : 0);
        }
        const int dx = g.mouse_dx.exchange(0, std::memory_order_acq_rel);
        const int dy = g.mouse_dy.exchange(0, std::memory_order_acq_rel);
        const int lmb = g.mouse_lmb.exchange(0, std::memory_order_acq_rel);
        const int rmb = g.mouse_rmb.exchange(0, std::memory_order_acq_rel);
        if (dx != 0 || dy != 0 || lmb != 0 || rmb != 0) {
            char mbuf[128];
            std::snprintf(mbuf, sizeof(mbuf), R"({"cmd":"mouse","dx":"%d","dy":"%d","lmb":"%d","rmb":"%d"})", dx, dy, lmb, rmb);
            status(mbuf);
        }
    }
    g.log_t += dt;
    bool logged = false;
    int new_hi = 0;
    for (int i = 0; i < kSlots; ++i) {
        tick_slot(g.slots[i], i, logged);
        if (g.slots[i].cur.load(std::memory_order_relaxed))
            new_hi = i + 1;
    }
    g.slot_hi.store(new_hi, std::memory_order_release);
    if (logged)
        g.log_t = 0;
    g.stale_t += dt;
    if (g.stale_t >= 1.0) {
        g.stale_t = 0;
        // NPC slots the game stopped evaluating (no pose / fast-pose pass for 1 s): the ped freezes on its
        // last frame. Hand them to the script, which forces an AI + animation update on them.
        const double wnow = now_s();
        const double anow = anim_now_s();
        std::string list;
        int cnt = 0;
        for (int i = 1; i < kSlots && cnt < 96; ++i) {
            Active* a = g.slots[i].cur.load(std::memory_order_acquire);
            if (!a || !a->state || a->t_stop.load(std::memory_order_relaxed) > 0)
                continue;
            const bool stale = a->calls.load(std::memory_order_relaxed) > 0 ? (wnow - a->dg_prog_t > 1.0) : (anow - a->t_created > 2.0);
            if (!stale)
                continue;
            if (!list.empty())
                list += ' ';
            list += hex_of(a->handle);
            ++cnt;
            if (cnt % 48 == 0) {
                status(std::string(R"({"cmd":"stale","list":")") + list + R"("})");
                list.clear();
            }
        }
        if (!list.empty())
            status(std::string(R"({"cmd":"stale","list":")") + list + R"("})");
    }
    g.dg_t += dt;
    poll_input_gate_hooks(dt);
    poll_pad_bridge(dt);
    if (g.dg_t >= 5.0) {
        g.dg_t = 0;
        // Party Mode diagnostics: how many NPC slots the pose pass is really driving. "stale" = posed
        // before but no pose pass for 3 s (off-screen / culled / anim LOD frozen), "armed" = never
        // reached by the pose pass yet, "failed" = rig could not be prepared.
        const double wnow = now_s();
        int n = 0, live = 0, stale = 0, armed = 0, failed = 0, stopping = 0, dorm = 0;
        int st_unseen = 0, st_bail[5] = {0, 0, 0, 0, 0};
        for (int i = 1; i < kSlots; ++i) {
            Active* a = g.slots[i].cur.load(std::memory_order_acquire);
            if (!a)
                continue;
            ++n;
            if (a->t_stop.load(std::memory_order_relaxed) > 0)
                ++stopping;
            else if (!a->state)
                ++dorm;
            else if (a->prep.load(std::memory_order_relaxed) < 0)
                ++failed;
            else if (a->calls.load(std::memory_order_relaxed) == 0)
                ++armed;
            else if (wnow - a->dg_prog_t < 3.0)
                ++live;
            else {
                ++stale;
                if (wnow - a->dg_seen_t > 1.0)
                    ++st_unseen; // the game itself stopped evaluating this skeleton
                else
                    ++st_bail[std::clamp(a->bail.load(std::memory_order_relaxed), 0, 4)];
            }
        }
        const int lost = g.dg_lost.exchange(0, std::memory_order_relaxed);
        const int reb = g.dg_rebind.exchange(0, std::memory_order_relaxed);
        const int rej = g.dg_reject.exchange(0, std::memory_order_relaxed);
        const int wentd = g.dg_dormant.exchange(0, std::memory_order_relaxed);
        const int rearm = g.dg_rearm.exchange(0, std::memory_order_relaxed);
        const int rearm_bc = g.dg_rearm_bc.exchange(0, std::memory_order_relaxed);
        if (stale > 0)
            plog(VISE_LOG_INFO, "vi-emotes-pose: stale %d = not evaluated by the game %d + evaluated but skipped %d (prep %d, frame %d, bone count %d, mask %d, other %d); last 5 s: re-armed %d (%d by bone count)",
                 stale, st_unseen, stale - st_unseen, st_bail[1], st_bail[2], st_bail[3], st_bail[4], st_bail[0], rearm, rearm_bc);
        else if (rearm > 0)
            plog(VISE_LOG_INFO, "vi-emotes-pose: last 5 s: re-armed %d (%d by bone count)", rearm, rearm_bc);
        if (n > 0 || lost > 0 || rej > 0)
            plog(VISE_LOG_INFO, "vi-emotes-pose: npc slots %d (live %d, stale %d, armed %d, dormant %d, failed %d, stopping %d); last 5 s: lost %d, went dormant %d, rebinds %d, rejected %d",
                 n, live, stale, armed, dorm, failed, stopping, lost, wentd, reb, rej);
    }
    free_retired();
}

bool seh_read_shop_toggle_arg(void* ctx, bool* out_open)
{
    __try {
        if (!is_valid_ptr(ctx))
            return false;
        const auto* bytes = static_cast<const uint8_t*>(ctx);
        const int32_t nargs = *reinterpret_cast<const int32_t*>(bytes + 0x10);
        if (nargs < 1)
            return false;
        const uint32_t* args = *reinterpret_cast<const uint32_t* const*>(bytes);
        if (!is_valid_ptr(args))
            return false;
        *out_open = (args[0] != 0u);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void on_shop_menu_toggled(void* ctx)
{
    bool open = false;
    if (seh_read_shop_toggle_arg(ctx, &open))
        g.shop_menu_open.store(open, std::memory_order_release);
    if (g.shop_toggle_original)
        g.shop_toggle_original(ctx);
}

bool check_fn(const GameFn& f, const char* name)
{
    if (std::memcmp(reinterpret_cast<const void*>(g.base + f.rva), f.start, sizeof(f.start)) != 0) {
        plog(VISE_LOG_WARN, "vi-emotes-pose: %s does not match game build 1.0.2.1", name);
        return false;
    }
    return true;
}

// ---- Universal other-mod input gate while the emote wheel is open -------------------------------
// Silences gamepad and keyboard polling from other mod menus (vise-menu.asi, Kerosene.asi,
// Menyoo version.dll, ViceHook.dll, and any third-party .asi/.dll) while the emote wheel is
// open + during post-close release grace, while keeping input intact for GTA VI and VI Emotes.

struct GateRange {
    uintptr_t lo = 0;
    uintptr_t hi = 0;
};

struct GateNearHook {
    bool installed = false;
    uint8_t* target = nullptr;
    size_t copy_len = 0;
    uint8_t orig_bytes[16]{};
    void* trampoline = nullptr;
};

struct GateSlotHook {
    bool installed = false;
    void** slot = nullptr;
    void* orig_fn = nullptr;
    void* direct_fn = nullptr; // real OS/SDL function on disk when a 3rd-party mod hooked slot before us
};

struct GateIatBypass {
    void** slot = nullptr;
    void* orig_mod_fn = nullptr;
    void* stub = nullptr;
};

struct GateTrampPage {
    uint8_t* base = nullptr;
    size_t used = 0;
    size_t cap = 0;
};

struct GateHidHandle {
    HANDLE h = nullptr;
    bool is_hid = false;
    uint16_t vid = 0;
    uint16_t pid = 0;
};

struct GatePendingOv {
    OVERLAPPED* ov = nullptr;
    HANDLE h = nullptr;
    uint8_t* buf = nullptr;
    DWORD cap = 0;
};

struct GateBlockLogEntry {
    const char* api = nullptr;
    uintptr_t mod_base = 0;
};

struct InputGate {
    std::mutex mtx;
    GateRange allow[32]{};
    std::atomic<int> allow_cnt{0};
    std::atomic<uint8_t> active_byte{0};
    std::vector<GateTrampPage> pages;
    std::vector<GateIatBypass> iat_bypasses;
    int hooked_cnt = 0;
    int bypass_cnt = 0;
    bool logged_once = false;

    std::mutex hid_mtx;
    GateHidHandle hid_handles[64]{};
    int hid_next = 0;
    GatePendingOv pending_ov[64]{};
    int ov_next = 0;

    std::mutex log_mtx;
    GateBlockLogEntry logged_blocks[24]{};
    int logged_block_cnt = 0;

    GateNearHook x14_get_state{};
    GateNearHook x14_get_state_ex{};
    GateNearHook x14_raw_state{};
    GateNearHook x14_compat_state{};
    GateNearHook x910_get_state{};
    GateNearHook x13_get_state{};
    GateNearHook x13_get_state_ex{};
    GateNearHook vh_get_pad{};
    GateNearHook u32_async_key{};
    GateNearHook u32_key_state{};
    GateSlotHook u32_kbd_state{};
    GateSlotHook u32_raw_input{};
    GateNearHook u32_raw_buf{};
    GateNearHook w32u_async_key{};
    GateNearHook hid_usages{};
    GateNearHook hid_usage_val{};
    GateNearHook hidd_get_attrs{};
    GateNearHook hidd_get_ppd{};
    GateNearHook hidd_input_rep{};
    GateNearHook kb_read_file{};
    GateNearHook kb_get_ov{};
    GateNearHook kb_get_ov_ex{};
    GateNearHook nt_read_file{};
    GateNearHook mm_joy_pos{};
    GateNearHook mm_joy_pos_ex{};
    GateSlotHook sdl_gp_btn{};
    GateSlotHook sdl_gp_axis{};
    GateSlotHook sdl_joy_btn{};
    GateSlotHook sdl_joy_axis{};
    GateSlotHook sdl_joy_hat{};
    GateSlotHook sdl_kbd_state{};
} g_gate;

struct JoyInfoEx {
    DWORD dwSize;
    DWORD dwFlags;
    DWORD dwXpos;
    DWORD dwYpos;
    DWORD dwZpos;
    DWORD dwRpos;
    DWORD dwUpos;
    DWORD dwVpos;
    DWORD dwButtons;
    DWORD dwButtonNumber;
    DWORD dwPOV;
    DWORD dwReserved1;
    DWORD dwReserved2;
};

struct JoyInfo {
    UINT wXpos;
    UINT wYpos;
    UINT wZpos;
    UINT wButtons;
};

struct HidAttributes {
    ULONG Size;
    USHORT VendorID;
    USHORT ProductID;
    USHORT VersionNumber;
};

struct NtIoStatusBlock {
    union {
        LONG Status;
        void* Pointer;
    };
    ULONG_PTR Information;
};

using XInputGetStateFn = DWORD(WINAPI*)(DWORD, void*);
using ViceGetPadStateFn = uint8_t (*)(void*);
using GetAsyncKeyStateFn = SHORT(WINAPI*)(int);
using GetKeyStateFn = SHORT(WINAPI*)(int);
using GetKeyboardStateFn = BOOL(WINAPI*)(PBYTE);
using GetRawInputDataFn = UINT(WINAPI*)(HRAWINPUT, UINT, LPVOID, PUINT, UINT);
using GetRawInputBufferFn = UINT(WINAPI*)(PRAWINPUT, PUINT, UINT);
using HidPGetUsagesFn = LONG(WINAPI*)(int, uint16_t, uint16_t, uint16_t*, uint32_t*, void*, char*, uint32_t);
using HidPGetUsageValueFn = LONG(WINAPI*)(int, uint16_t, uint16_t, uint16_t, uint32_t*, void*, char*, uint32_t);
using HidDGetAttrsFn = BOOLEAN(WINAPI*)(HANDLE, HidAttributes*);
using HidDGetPpdFn = BOOLEAN(WINAPI*)(HANDLE, void**);
using HidDGetInputReportFn = BOOLEAN(WINAPI*)(HANDLE, PVOID, ULONG);
using ReadFileFn = BOOL(WINAPI*)(HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);
using GetOverlappedResultFn = BOOL(WINAPI*)(HANDLE, LPOVERLAPPED, LPDWORD, BOOL);
using GetOverlappedResultExFn = BOOL(WINAPI*)(HANDLE, LPOVERLAPPED, LPDWORD, DWORD, BOOL);
using NtReadFileFn = LONG(NTAPI*)(HANDLE, HANDLE, void*, void*, NtIoStatusBlock*, void*, ULONG, LARGE_INTEGER*, PULONG);
using JoyGetPosFn = UINT(WINAPI*)(UINT, JoyInfo*);
using JoyGetPosExFn = UINT(WINAPI*)(UINT, JoyInfoEx*);
using SdlGpBtnFn = uint8_t (*)(void*, int);
using SdlGpAxisFn = int16_t (*)(void*, int);
using SdlJoyBtnFn = uint8_t (*)(void*, int);
using SdlJoyAxisFn = int16_t (*)(void*, int);
using SdlJoyHatFn = uint8_t (*)(void*, int);
using SdlKbdStateFn = const uint8_t* (*)(int*);

void log_gate_block_once(const char* api_name, void* caller)
{
    HMODULE mod = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(caller), &mod);
    const uintptr_t mb = reinterpret_cast<uintptr_t>(mod);
    {
        std::lock_guard lk(g_gate.log_mtx);
        for (int i = 0; i < g_gate.logged_block_cnt; ++i) {
            if (g_gate.logged_blocks[i].api == api_name && g_gate.logged_blocks[i].mod_base == mb)
                return;
        }
        if (g_gate.logged_block_cnt >= 24)
            return;
        g_gate.logged_blocks[g_gate.logged_block_cnt++] = {api_name, mb};
    }
    char mod_name[MAX_PATH] = "unknown";
    if (mod) {
        wchar_t wpath[MAX_PATH]{};
        if (GetModuleFileNameW(mod, wpath, MAX_PATH) > 0) {
            const wchar_t* slash = wcsrchr(wpath, L'\\');
            const wchar_t* base_w = slash ? slash + 1 : wpath;
            WideCharToMultiByte(CP_UTF8, 0, base_w, -1, mod_name, MAX_PATH, nullptr, nullptr);
        }
    }
    plog(VISE_LOG_INFO, "vi-emotes-pose: input gate blocked %s from %s", api_name, mod_name);
}

uint32_t sony_bt_crc32(const uint8_t* data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    auto feed = [&](uint8_t b) {
        crc ^= b;
        for (int i = 0; i < 8; ++i)
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
    };
    feed(0xA1u);
    for (size_t i = 0; i < len; ++i)
        feed(data[i]);
    return ~crc;
}

void neutralize_hid_report(uint8_t* buf, size_t len, uint16_t vid, uint16_t pid)
{
    if (!buf || len < 4)
        return;
    const uint8_t rid = buf[0];
    const bool is_dualsense = (vid == 0x054Cu) && (pid == 0x0CE6u || pid == 0x0DF2u);
    const bool is_sony = (vid == 0x054Cu);
    const bool is_nintendo = (vid == 0x057Eu);

    if (is_dualsense && rid == 0x01u && len >= 48) {
        // DualSense USB report 0x01
        buf[1] = 0x80u;
        buf[2] = 0x80u;
        buf[3] = 0x80u;
        buf[4] = 0x80u;
        buf[5] = 0x00u;
        buf[6] = 0x00u;
        buf[8] = 0x08u;
        buf[9] = 0x00u;
        buf[10] = 0x00u;
        return;
    }
    if (is_dualsense && rid == 0x31u && len >= 12) {
        // DualSense Bluetooth report 0x31
        buf[2] = 0x80u;
        buf[3] = 0x80u;
        buf[4] = 0x80u;
        buf[5] = 0x80u;
        buf[6] = 0x00u;
        buf[7] = 0x00u;
        buf[9] = 0x08u;
        buf[10] = 0x00u;
        buf[11] = 0x00u;
        if (len >= 78) {
            const uint32_t crc = sony_bt_crc32(buf, 74);
            std::memcpy(buf + 74, &crc, 4);
        }
        return;
    }
    if ((is_sony || rid == 0x11u) && rid == 0x11u && len >= 12) {
        // DualShock 4 Bluetooth extended report 0x11 (78 bytes)
        buf[3] = 0x80u;
        buf[4] = 0x80u;
        buf[5] = 0x80u;
        buf[6] = 0x80u;
        buf[7] = 0x08u;
        buf[8] = 0x00u;
        buf[9] &= 0xFCu;
        buf[10] = 0x00u;
        buf[11] = 0x00u;
        if (len >= 78) {
            const uint32_t crc = sony_bt_crc32(buf, 74);
            std::memcpy(buf + 74, &crc, 4);
        }
        return;
    }
    if (is_sony && rid == 0x01u && len >= 10) {
        // DualShock 4 USB or basic Bluetooth report 0x01 (also DualSense basic BT 0x01)
        buf[1] = 0x80u;
        buf[2] = 0x80u;
        buf[3] = 0x80u;
        buf[4] = 0x80u;
        buf[5] = 0x08u;
        buf[6] = 0x00u;
        buf[7] &= 0xFCu;
        buf[8] = 0x00u;
        buf[9] = 0x00u;
        return;
    }
    if (is_nintendo && rid == 0x30u && len >= 12) {
        // Nintendo Switch Pro full report 0x30
        buf[3] = 0x00u;
        buf[4] = 0x00u;
        buf[5] = 0x00u;
        buf[6] = 0x00u;
        buf[7] = 0x08u;
        buf[8] = 0x80u;
        buf[9] = 0x00u;
        buf[10] = 0x08u;
        buf[11] = 0x80u;
        return;
    }
    if (is_nintendo && rid == 0x3Fu && len >= 4) {
        buf[1] = 0x00u;
        buf[2] = 0x00u;
        buf[3] = 0x08u;
        return;
    }
    // Generic fallback for any other HID gamepad report
    if (len >= 10) {
        buf[1] = 0x80u;
        buf[2] = 0x80u;
        buf[3] = 0x80u;
        buf[4] = 0x80u;
        buf[5] = 0x08u;
        buf[6] = 0x00u;
        buf[7] = 0x00u;
        buf[8] = 0x00u;
        buf[9] = 0x00u;
    }
}

void record_hid_handle(HANDLE h, bool is_hid, uint16_t vid, uint16_t pid)
{
    if (!h || h == INVALID_HANDLE_VALUE)
        return;
    std::lock_guard lk(g_gate.hid_mtx);
    for (int i = 0; i < 64; ++i) {
        if (g_gate.hid_handles[i].h == h) {
            g_gate.hid_handles[i] = {h, is_hid, vid, pid};
            return;
        }
    }
    g_gate.hid_handles[g_gate.hid_next & 63] = {h, is_hid, vid, pid};
    ++g_gate.hid_next;
}

HidDGetAttrsFn g_orig_hidd_get_attrs = nullptr;

bool lookup_or_probe_hid_handle(HANDLE h, DWORD read_len, uint16_t& vid_out, uint16_t& pid_out, bool allow_probe)
{
    if (!h || h == INVALID_HANDLE_VALUE)
        return false;
    {
        std::lock_guard lk(g_gate.hid_mtx);
        for (int i = 0; i < 64; ++i) {
            if (g_gate.hid_handles[i].h == h) {
                if (g_gate.hid_handles[i].is_hid) {
                    vid_out = g_gate.hid_handles[i].vid;
                    pid_out = g_gate.hid_handles[i].pid;
                    return true;
                }
                return false;
            }
        }
    }
    if (!allow_probe || read_len == 0 || read_len > 4096 || !g_orig_hidd_get_attrs)
        return false;
    if (GetFileType(h) == FILE_TYPE_DISK) {
        record_hid_handle(h, false, 0, 0);
        return false;
    }
    HidAttributes attr{};
    attr.Size = sizeof(attr);
    if (g_orig_hidd_get_attrs(h, &attr)) {
        record_hid_handle(h, true, attr.VendorID, attr.ProductID);
        vid_out = attr.VendorID;
        pid_out = attr.ProductID;
        return true;
    }
    record_hid_handle(h, false, 0, 0);
    return false;
}

void record_pending_ov(OVERLAPPED* ov, HANDLE h, void* buf, DWORD cap)
{
    if (!ov || !buf)
        return;
    std::lock_guard lk(g_gate.hid_mtx);
    for (int i = 0; i < 64; ++i) {
        if (g_gate.pending_ov[i].ov == ov) {
            g_gate.pending_ov[i] = {ov, h, static_cast<uint8_t*>(buf), cap};
            return;
        }
    }
    g_gate.pending_ov[g_gate.ov_next & 63] = {ov, h, static_cast<uint8_t*>(buf), cap};
    ++g_gate.ov_next;
}

bool consume_pending_ov(OVERLAPPED* ov, HANDLE& h_out, uint8_t*& buf_out, DWORD& cap_out)
{
    if (!ov)
        return false;
    std::lock_guard lk(g_gate.hid_mtx);
    for (int i = 0; i < 64; ++i) {
        if (g_gate.pending_ov[i].ov == ov) {
            h_out = g_gate.pending_ov[i].h;
            buf_out = g_gate.pending_ov[i].buf;
            cap_out = g_gate.pending_ov[i].cap;
            g_gate.pending_ov[i].ov = nullptr;
            return true;
        }
    }
    return false;
}

inline bool input_gate_active()
{
    if (g.wheel_open.load(std::memory_order_acquire) || g.wheel_hold.load(std::memory_order_acquire))
        return true;
    const uint64_t until = g.wheel_lock_until_ms.load(std::memory_order_acquire);
    return until != 0 && GetTickCount64() < until;
}

void sync_gate_active_byte()
{
    g_gate.active_byte.store(input_gate_active() ? 1u : 0u, std::memory_order_release);
}

inline bool is_allowed_input_caller(void* ret_addr)
{
    const uintptr_t p = reinterpret_cast<uintptr_t>(ret_addr);
    const int n = g_gate.allow_cnt.load(std::memory_order_acquire);
    for (int i = 0; i < n; ++i) {
        if (p >= g_gate.allow[i].lo && p < g_gate.allow[i].hi)
            return true;
    }
    return false;
}

bool pe_image_range(void* base_ptr, uintptr_t& lo, uintptr_t& hi)
{
    if (!base_ptr)
        return false;
    const auto* base = static_cast<const uint8_t*>(base_ptr);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0 || dos->e_lfanew > 0x10000)
        return false;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.SizeOfImage == 0)
        return false;
    lo = reinterpret_cast<uintptr_t>(base);
    hi = lo + nt->OptionalHeader.SizeOfImage;
    return hi > lo;
}

void add_allow_range_locked(uintptr_t lo, uintptr_t hi)
{
    if (hi <= lo)
        return;
    const int cur = g_gate.allow_cnt.load(std::memory_order_relaxed);
    for (int i = 0; i < cur; ++i) {
        if (g_gate.allow[i].lo == lo && g_gate.allow[i].hi == hi)
            return;
    }
    if (cur >= 32)
        return;
    g_gate.allow[cur].lo = lo;
    g_gate.allow[cur].hi = hi;
    g_gate.allow_cnt.store(cur + 1, std::memory_order_release);
}

void add_allow_module_locked(HMODULE mod)
{
    uintptr_t lo = 0, hi = 0;
    if (pe_image_range(mod, lo, hi))
        add_allow_range_locked(lo, hi);
}

void refresh_allowlist_locked()
{
    add_allow_module_locked(GetModuleHandleW(nullptr));
    HMODULE self = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&input_gate_active), &self))
        add_allow_module_locked(self);
    if (g.base) {
        uintptr_t lo = 0, hi = 0;
        if (pe_image_range(reinterpret_cast<void*>(g.base), lo, hi))
            add_allow_range_locked(lo, hi);
    }
    static constexpr const wchar_t* kAllowedMods[] = {
        L"vise-luau.asi", L"vise_core.dll", L"vise-mnk.asi", L"xinput1_4.dll", L"SDL3.dll",
        L"user32.dll",    L"win32u.dll",    L"hid.dll",      L"winmm.dll",     L"winmmbase.dll",
        L"kernel32.dll",  L"kernelbase.dll", L"ntdll.dll",
    };
    for (const wchar_t* name : kAllowedMods)
        add_allow_module_locked(GetModuleHandleW(name));
}

uint8_t* alloc_near_trampoline_locked(void* target, size_t need)
{
    const intptr_t t = reinterpret_cast<intptr_t>(target);
    constexpr intptr_t kMaxDist = 0x70000000ll;
    for (GateTrampPage& pg : g_gate.pages) {
        const intptr_t p = reinterpret_cast<intptr_t>(pg.base + pg.used);
        const intptr_t d = p - t;
        if (d > -kMaxDist && d < kMaxDist && pg.used + need <= pg.cap) {
            uint8_t* out = pg.base + pg.used;
            pg.used += (need + 15u) & ~size_t{15u};
            return out;
        }
    }
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    const uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000u;
    const uintptr_t min_a = reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress);
    const uintptr_t max_a = reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress);
    const uintptr_t center = (reinterpret_cast<uintptr_t>(target) / gran) * gran;
    for (int dir = 0; dir < 2; ++dir) {
        for (uintptr_t step = gran; step < static_cast<uintptr_t>(kMaxDist); step += gran) {
            uintptr_t cand = 0;
            if (dir == 0) {
                if (center + step < center || center + step >= max_a)
                    break;
                cand = center + step;
            } else {
                if (center < step || center - step < min_a)
                    break;
                cand = center - step;
            }
            MEMORY_BASIC_INFORMATION mbi{};
            if (VirtualQuery(reinterpret_cast<void*>(cand), &mbi, sizeof(mbi)) == 0)
                break;
            if (mbi.State != MEM_FREE) {
                if (dir == 0) {
                    const uintptr_t skip = (reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize);
                    if (skip > cand)
                        step = ((skip - center + gran - 1u) / gran) * gran - gran;
                }
                continue;
            }
            void* mem = VirtualAlloc(reinterpret_cast<void*>(cand), 4096, MEM_COMMIT | MEM_RESERVE,
                                     PAGE_EXECUTE_READWRITE);
            if (mem) {
                GateTrampPage pg{static_cast<uint8_t*>(mem), 0, 4096};
                pg.used = (need + 15u) & ~size_t{15u};
                g_gate.pages.push_back(pg);
                return static_cast<uint8_t*>(mem);
            }
        }
    }
    return nullptr;
}

size_t match_safe_x64_prologue(const uint8_t* p)
{
    // mov [rsp+8], rbx; push rdi (6 bytes) -> xinput1_4/9_1_0/1_3, user32!GetAsyncKeyState
    if (p[0] == 0x48 && p[1] == 0x89 && p[2] == 0x5C && p[3] == 0x24 && p[4] == 0x08 && p[5] == 0x57)
        return 6;
    // mov [rsp+8], rbx; mov [rsp+10], rsi/rbp (5 bytes copied) -> xinput1_4!compat, kernelbase!ReadFile/GetOverlappedResult
    if (p[0] == 0x48 && p[1] == 0x89 && p[2] == 0x5C && p[3] == 0x24 && p[4] == 0x08 && p[5] == 0x48 && p[6] == 0x89)
        return 5;
    // mov [rsp+18], rbx; push rbp/rdi (5 bytes copied) -> hid!HidD_GetAttributes, hid!HidD_GetPreparsedData
    if (p[0] == 0x48 && p[1] == 0x89 && p[2] == 0x5C && p[3] == 0x24 && p[4] == 0x18 && (p[5] == 0x55 || p[5] == 0x57))
        return 5;
    // push rdi; sub rsp, imm8 (6 bytes) -> ViceHook!getPadState
    if (p[0] == 0x40 && p[1] == 0x57 && p[2] == 0x48 && p[3] == 0x83 && p[4] == 0xEC)
        return 6;
    // push rbx; sub rsp, imm8 (6 bytes) -> user32!GetKeyState
    if (p[0] == 0x40 && p[1] == 0x53 && p[2] == 0x48 && p[3] == 0x83 && p[4] == 0xEC)
        return 6;
    // mov r10, rcx; mov eax, imm32 (8 bytes) -> win32u!NtUserGetAsyncKeyState (all Win10/11 builds)
    if (p[0] == 0x4C && p[1] == 0x8B && p[2] == 0xD1 && p[3] == 0xB8)
        return 8;
    // mov [rsp+20], rbp; push rdi (6 bytes) -> hid!HidP_GetUsageValue
    if (p[0] == 0x48 && p[1] == 0x89 && p[2] == 0x6C && p[3] == 0x24 && p[4] == 0x20 && p[5] == 0x57)
        return 6;
    // mov rax, rsp; mov [rax+20], r9 (7 bytes) -> hid!HidP_GetUsages
    if (p[0] == 0x48 && p[1] == 0x8B && p[2] == 0xC4 && p[3] == 0x4C && p[4] == 0x89 && p[5] == 0x48 && p[6] == 0x20)
        return 7;
    // sub rsp, 0x48; lea rax, [rsp+0x68] (9 bytes) -> hid!HidD_GetInputReport
    if (p[0] == 0x48 && p[1] == 0x83 && p[2] == 0xEC && p[3] == 0x48 && p[4] == 0x48 && p[5] == 0x8D && p[6] == 0x44 &&
        p[7] == 0x24 && p[8] == 0x68)
        return 9;
    // sub rsp, 0x28; mov rax, gs:[0x30] (13 bytes) -> user32!GetRawInputBuffer
    if (p[0] == 0x48 && p[1] == 0x83 && p[2] == 0xEC && p[3] == 0x28 && p[4] == 0x65 && p[5] == 0x48 && p[6] == 0x8B &&
        p[7] == 0x04 && p[8] == 0x25 && p[9] == 0x30 && p[10] == 0x00 && p[11] == 0x00 && p[12] == 0x00)
        return 13;
    return 0;
}

bool install_near_hook_locked(GateNearHook& h, void* target_fn, void* detour_fn, void** orig_out)
{
    if (h.installed || !target_fn || !detour_fn)
        return h.installed;
    auto* t = static_cast<uint8_t*>(target_fn);
    const size_t copy_len = match_safe_x64_prologue(t);
    if (copy_len < 5 || copy_len > 14)
        return false;
    uint8_t* mem = alloc_near_trampoline_locked(t, 64);
    if (!mem)
        return false;

    // [0..13]: detour bridge -> FF 25 00 00 00 00 <abs64 detour_fn>
    uint8_t* bridge = mem;
    bridge[0] = 0xFF;
    bridge[1] = 0x25;
    std::memset(bridge + 2, 0, 4);
    const uint64_t detour_addr = reinterpret_cast<uint64_t>(detour_fn);
    std::memcpy(bridge + 6, &detour_addr, 8);

    // [16..]: original trampoline -> <copied prologue> + FF 25 00 00 00 00 <abs64 target+copy_len>
    uint8_t* tramp = mem + 16;
    std::memcpy(tramp, t, copy_len);
    tramp[copy_len] = 0xFF;
    tramp[copy_len + 1] = 0x25;
    std::memset(tramp + copy_len + 2, 0, 4);
    const uint64_t resume_addr = reinterpret_cast<uint64_t>(t + copy_len);
    std::memcpy(tramp + copy_len + 6, &resume_addr, 8);
    FlushInstructionCache(GetCurrentProcess(), mem, 64);

    const int64_t rel = reinterpret_cast<int64_t>(bridge) - reinterpret_cast<int64_t>(t + 5);
    if (rel < INT32_MIN || rel > INT32_MAX)
        return false;

    std::memcpy(h.orig_bytes, t, copy_len);
    DWORD old_prot = 0;
    if (!VirtualProtect(t, copy_len < 8 ? 8 : copy_len, PAGE_EXECUTE_READWRITE, &old_prot))
        return false;
    *orig_out = tramp;
    const int32_t rel32 = static_cast<int32_t>(rel);
    if (copy_len <= 8) {
        uint8_t patch[8]{};
        std::memcpy(patch, t, 8);
        patch[0] = 0xE9;
        std::memcpy(patch + 1, &rel32, 4);
        for (size_t i = 5; i < copy_len; ++i)
            patch[i] = 0x90;
        uint64_t patch_q = 0;
        std::memcpy(&patch_q, patch, 8);
        _InterlockedExchange64(reinterpret_cast<volatile long long*>(t), static_cast<long long>(patch_q));
    } else {
        for (size_t i = 5; i < copy_len; ++i)
            t[i] = 0x90;
        uint8_t patch[8]{};
        std::memcpy(patch, t, 8);
        patch[0] = 0xE9;
        std::memcpy(patch + 1, &rel32, 4);
        uint64_t patch_q = 0;
        std::memcpy(&patch_q, patch, 8);
        _InterlockedExchange64(reinterpret_cast<volatile long long*>(t), static_cast<long long>(patch_q));
    }
    FlushInstructionCache(GetCurrentProcess(), t, copy_len < 8 ? 8 : copy_len);
    DWORD dummy = 0;
    VirtualProtect(t, copy_len < 8 ? 8 : copy_len, old_prot, &dummy);

    h.target = t;
    h.copy_len = copy_len;
    h.trampoline = tramp;
    h.installed = true;
    ++g_gate.hooked_cnt;
    return true;
}

// Reads the original pointer stored in a PE module's .data slot from disk (rebased to live module base)
// so if a 3rd-party mod (e.g. Menyoo) hooked an SDL3 slot before us, we can bypass it cleanly for allowed callers.
void* read_disk_pe_slot_target(HMODULE mod, void* live_slot)
{
    if (!mod || !live_slot)
        return nullptr;
    const uintptr_t base = reinterpret_cast<uintptr_t>(mod);
    const uintptr_t slot_addr = reinterpret_cast<uintptr_t>(live_slot);
    if (slot_addr <= base)
        return nullptr;
    const uint32_t slot_rva = static_cast<uint32_t>(slot_addr - base);
    wchar_t wpath[MAX_PATH]{};
    if (GetModuleFileNameW(mod, wpath, MAX_PATH) == 0)
        return nullptr;
    FILE* f = nullptr;
    if (_wfopen_s(&f, wpath, L"rb") != 0 || !f)
        return nullptr;
    void* result = nullptr;
    IMAGE_DOS_HEADER dos{};
    if (std::fread(&dos, sizeof(dos), 1, f) == 1 && dos.e_magic == IMAGE_DOS_SIGNATURE) {
        if (std::fseek(f, dos.e_lfanew, SEEK_SET) == 0) {
            IMAGE_NT_HEADERS64 nt{};
            if (std::fread(&nt, sizeof(nt), 1, f) == 1 && nt.Signature == IMAGE_NT_SIGNATURE) {
                const uint64_t pref_base = nt.OptionalHeader.ImageBase;
                const WORD nsec = nt.FileHeader.NumberOfSections;
                for (WORD i = 0; i < nsec; ++i) {
                    IMAGE_SECTION_HEADER sec{};
                    if (std::fread(&sec, sizeof(sec), 1, f) != 1)
                        break;
                    if (slot_rva >= sec.VirtualAddress && slot_rva + 8u <= sec.VirtualAddress + sec.SizeOfRawData) {
                        const uint32_t foff = sec.PointerToRawData + (slot_rva - sec.VirtualAddress);
                        uint64_t disk_val = 0;
                        if (std::fseek(f, static_cast<long>(foff), SEEK_SET) == 0 &&
                            std::fread(&disk_val, sizeof(disk_val), 1, f) == 1) {
                            if (disk_val >= pref_base && disk_val < pref_base + nt.OptionalHeader.SizeOfImage) {
                                result = reinterpret_cast<void*>(base + (disk_val - pref_base));
                            }
                        }
                        break;
                    }
                }
            }
        }
    }
    std::fclose(f);
    return result;
}

bool install_slot_hook_locked(GateSlotHook& h, HMODULE owner_mod, void* export_fn, void* detour_fn, void** orig_out,
                              void** direct_out = nullptr)
{
    if (h.installed || !export_fn || !detour_fn)
        return h.installed;
    const auto* p = static_cast<const uint8_t*>(export_fn);
    size_t instr_len = 0;
    int32_t disp = 0;
    if (p[0] == 0x48 && p[1] == 0xFF && p[2] == 0x25) {
        instr_len = 7;
        std::memcpy(&disp, p + 3, 4);
    } else if (p[0] == 0xFF && p[1] == 0x25) {
        instr_len = 6;
        std::memcpy(&disp, p + 2, 4);
    } else {
        return false;
    }
    auto** slot = reinterpret_cast<void**>(const_cast<uint8_t*>(p + instr_len) + disp);
    DWORD old_prot = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old_prot))
        return false;
    void* orig = *slot;
    void* direct = orig;
    if (owner_mod && !is_allowed_input_caller(orig)) {
        if (void* disk_fn = read_disk_pe_slot_target(owner_mod, slot))
            direct = disk_fn;
    }
    *orig_out = orig;
    if (direct_out)
        *direct_out = direct;
    InterlockedExchangePointer(slot, detour_fn);
    DWORD dummy = 0;
    VirtualProtect(slot, sizeof(void*), old_prot, &dummy);

    h.slot = slot;
    h.orig_fn = orig;
    h.direct_fn = direct;
    h.installed = true;
    ++g_gate.hooked_cnt;
    return true;
}

void remove_near_hook_locked(GateNearHook& h)
{
    if (!h.installed || !h.target)
        return;
    const size_t prot_len = h.copy_len < 8 ? 8 : h.copy_len;
    DWORD old_prot = 0;
    if (VirtualProtect(h.target, prot_len, PAGE_EXECUTE_READWRITE, &old_prot)) {
        if (h.copy_len <= 8) {
            uint8_t restore[8]{};
            std::memcpy(restore, h.target, 8);
            std::memcpy(restore, h.orig_bytes, h.copy_len);
            uint64_t q = 0;
            std::memcpy(&q, restore, 8);
            _InterlockedExchange64(reinterpret_cast<volatile long long*>(h.target), static_cast<long long>(q));
        } else {
            std::memcpy(h.target, h.orig_bytes, h.copy_len);
        }
        FlushInstructionCache(GetCurrentProcess(), h.target, prot_len);
        DWORD dummy = 0;
        VirtualProtect(h.target, prot_len, old_prot, &dummy);
    }
    h.installed = false;
}

// Wraps any hijacked IAT entry in an allowed host module (e.g. vodka.exe or SDL3.dll hooked by
// Menyoo version.dll for input snooping) with a signature-agnostic 43-byte x64 bypass stub:
//   wheel closed -> calls orig_mod_fn (Menyoo works normally)
//   wheel open   -> calls real_os_fn directly (bypasses Menyoo snoop, keeps game + VI Emotes 100% live)
uint8_t* emit_iat_bypass_stub_locked(void* orig_mod_fn, void* real_os_fn)
{
    uint8_t* mem = alloc_near_trampoline_locked(reinterpret_cast<void*>(&g_gate), 48);
    if (!mem) {
        // Fallback: allocate anywhere (stub only uses absolute 64-bit addresses)
        void* p = VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (!p)
            return nullptr;
        g_gate.pages.push_back({static_cast<uint8_t*>(p), 48, 4096});
        mem = static_cast<uint8_t*>(p);
    }
    const uint64_t flag_addr = reinterpret_cast<uint64_t>(&g_gate.active_byte);
    const uint64_t orig_addr = reinterpret_cast<uint64_t>(orig_mod_fn);
    const uint64_t real_addr = reinterpret_cast<uint64_t>(real_os_fn);
    uint8_t* c = mem;
    // mov rax, flag_addr (10B)
    *c++ = 0x48;
    *c++ = 0xB8;
    std::memcpy(c, &flag_addr, 8);
    c += 8;
    // cmp byte ptr [rax], 0 (3B)
    *c++ = 0x80;
    *c++ = 0x38;
    *c++ = 0x00;
    // jne +17 (2B) -> jumps over 3B NOP pad + 6B indirect jmp + 8B aligned orig_addr
    *c++ = 0x75;
    *c++ = 0x11;
    // 3B NOP pad so orig_addr sits at 8-byte aligned offset +24 (atomic hot-reload updates)
    *c++ = 0x90;
    *c++ = 0x90;
    *c++ = 0x90;
    // jmp qword ptr [rip + 0]; dq orig_addr (14B; orig_addr @ +24)
    *c++ = 0xFF;
    *c++ = 0x25;
    std::memset(c, 0, 4);
    c += 4;
    std::memcpy(c, &orig_addr, 8);
    c += 8;
    // bypass: jmp qword ptr [rip + 0]; dq real_addr (14B; real_addr @ +38)
    *c++ = 0xFF;
    *c++ = 0x25;
    std::memset(c, 0, 4);
    c += 4;
    std::memcpy(c, &real_addr, 8);
    c += 8;
    FlushInstructionCache(GetCurrentProcess(), mem, 48);
    return mem;
}

bool is_iat_bypass_stub_locked(void* fn)
{
    for (const GateIatBypass& b : g_gate.iat_bypasses) {
        if (b.stub == fn)
            return true;
    }
    return false;
}

void install_host_iat_bypasses_for_module_locked(HMODULE host_mod)
{
    if (!host_mod)
        return;
    const auto* base = reinterpret_cast<const uint8_t*>(host_mod);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE)
        return;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE)
        return;
    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress || !dir.Size)
        return;

    auto is_watched_fn = [](const char* name) -> bool {
        static constexpr const char* kWatched[] = {
            "ReadFile",           "GetOverlappedResult", "GetOverlappedResultEx",
            "CreateFileW",        "CreateFileA",         "HidD_GetAttributes",
            "HidD_GetPreparsedData", "HidD_GetInputReport", "HidP_GetUsages",
            "HidP_GetUsageValue", "XInputGetState",      "GetRawInputData",
            "GetRawInputBuffer",  "GetAsyncKeyState",    "GetKeyState",
            "GetKeyboardState",   "SDL_GetGamepadButton","SDL_GetGamepadAxis",
            "SDL_GetJoystickButton", "SDL_GetJoystickAxis", "SDL_GetJoystickHat",
            "SDL_GetKeyboardState", "joyGetPosEx",       "joyGetPos",
        };
        for (const char* w : kWatched)
            if (_stricmp(name, w) == 0)
                return true;
        return false;
    };

    const auto* imp = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress);
    for (; imp->Name != 0; ++imp) {
        const char* dll_name = reinterpret_cast<const char*>(base + imp->Name);
        if (!imp->OriginalFirstThunk || !imp->FirstThunk)
            continue;
        HMODULE dep_mod = GetModuleHandleA(dll_name);
        if (!dep_mod)
            continue;
        const auto* oft = reinterpret_cast<const IMAGE_THUNK_DATA64*>(base + imp->OriginalFirstThunk);
        auto* ft = reinterpret_cast<IMAGE_THUNK_DATA64*>(const_cast<uint8_t*>(base) + imp->FirstThunk);
        for (; oft->u1.AddressOfData != 0; ++oft, ++ft) {
            void* cur = reinterpret_cast<void*>(ft->u1.Function);
            if (!cur || is_allowed_input_caller(cur) || is_iat_bypass_stub_locked(cur))
                continue;
            void* real_fn = nullptr;
            if (IMAGE_SNAP_BY_ORDINAL64(oft->u1.Ordinal)) {
                const WORD ord = static_cast<WORD>(IMAGE_ORDINAL64(oft->u1.Ordinal));
                if (ord == 100 && _strnicmp(dll_name, "xinput", 6) == 0)
                    real_fn = reinterpret_cast<void*>(GetProcAddress(dep_mod, MAKEINTRESOURCEA(ord)));
            } else {
                const auto* ibn = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + oft->u1.AddressOfData);
                const char* fn_name = reinterpret_cast<const char*>(ibn->Name);
                if (!is_watched_fn(fn_name))
                    continue;
                real_fn = reinterpret_cast<void*>(GetProcAddress(dep_mod, fn_name));
            }
            if (!real_fn || real_fn == cur)
                continue;
            void** slot = reinterpret_cast<void**>(&ft->u1.Function);
            // Reuse existing stub if Kerosene/Menyoo reclaimed or hot-reloaded this IAT slot.
            // CRITICAL: Only refresh baked orig_addr if the previous orig_mod_fn's module was genuinely
            // unloaded (hot-reload). If the old module is still loaded (e.g. Menyoo/Kerosene reclaimed
            // the IAT on top of our stub and chained back to `stub`), overwriting orig_addr with `cur`
            // creates an infinite `stub -> cur -> stub` recursion (0xC00000FD stack overflow)!
            void* stub = nullptr;
            bool reused = false;
            for (GateIatBypass& existing : g_gate.iat_bypasses) {
                if (existing.slot == slot) {
                    stub = existing.stub;
                    if (existing.orig_mod_fn != cur) {
                        HMODULE old_mod = nullptr;
                        const BOOL old_alive = GetModuleHandleExW(
                            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(existing.orig_mod_fn), &old_mod);
                        if (!old_alive || !old_mod) {
                            auto* orig_ptr = reinterpret_cast<volatile LONG64*>(static_cast<uint8_t*>(stub) + 24);
                            InterlockedExchange64(orig_ptr, static_cast<LONG64>(reinterpret_cast<uintptr_t>(cur)));
                            FlushInstructionCache(GetCurrentProcess(), stub, 48);
                            existing.orig_mod_fn = cur;
                        }
                    }
                    reused = true;
                    break;
                }
            }
            if (!stub) {
                stub = emit_iat_bypass_stub_locked(cur, real_fn);
                if (!stub)
                    continue;
            }
            DWORD old_prot = 0;
            if (VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old_prot)) {
                InterlockedExchangePointer(slot, stub);
                DWORD dummy = 0;
                VirtualProtect(slot, sizeof(void*), old_prot, &dummy);
                if (!reused) {
                    g_gate.iat_bypasses.push_back({slot, cur, stub});
                    ++g_gate.bypass_cnt;
                }
            }
        }
    }
}

void remove_iat_bypasses_locked()
{
    for (GateIatBypass& b : g_gate.iat_bypasses) {
        if (!b.slot)
            continue;
        DWORD old_prot = 0;
        if (VirtualProtect(b.slot, sizeof(void*), PAGE_READWRITE, &old_prot)) {
            InterlockedExchangePointer(b.slot, b.orig_mod_fn);
            DWORD dummy = 0;
            VirtualProtect(b.slot, sizeof(void*), old_prot, &dummy);
        }
    }
    g_gate.iat_bypasses.clear();
}

void remove_slot_hook_locked(GateSlotHook& h)
{
    if (!h.installed || !h.slot)
        return;
    DWORD old_prot = 0;
    if (VirtualProtect(h.slot, sizeof(void*), PAGE_READWRITE, &old_prot)) {
        InterlockedExchangePointer(h.slot, h.orig_fn);
        DWORD dummy = 0;
        VirtualProtect(h.slot, sizeof(void*), old_prot, &dummy);
    }
    h.installed = false;
}

// ---- Detours ----

DWORD filter_xinput(XInputGetStateFn orig, const char* api, void* caller, DWORD idx, void* pState)
{
    const DWORD rc = orig(idx, pState);
    if (rc == ERROR_SUCCESS && pState && input_gate_active() && !is_allowed_input_caller(caller)) {
        log_gate_block_once(api, caller);
        std::memset(static_cast<uint8_t*>(pState) + 4, 0, 12);
    }
    return rc;
}

XInputGetStateFn g_orig_x14_get_state = nullptr;
DWORD WINAPI hk_x14_get_state(DWORD idx, void* st) { return filter_xinput(g_orig_x14_get_state, "XInputGetState", _ReturnAddress(), idx, st); }

XInputGetStateFn g_orig_x14_get_state_ex = nullptr;
DWORD WINAPI hk_x14_get_state_ex(DWORD idx, void* st) { return filter_xinput(g_orig_x14_get_state_ex, "XInputGetStateEx", _ReturnAddress(), idx, st); }

XInputGetStateFn g_orig_x14_raw_state = nullptr;
DWORD WINAPI hk_x14_raw_state(DWORD idx, void* st) { return filter_xinput(g_orig_x14_raw_state, "vise_xinput_get_raw_state", _ReturnAddress(), idx, st); }

XInputGetStateFn g_orig_x14_compat_state = nullptr;
DWORD WINAPI hk_x14_compat_state(DWORD idx, void* st) { return filter_xinput(g_orig_x14_compat_state, "vise_xinput_get_compat_state", _ReturnAddress(), idx, st); }

XInputGetStateFn g_orig_x910_get_state = nullptr;
DWORD WINAPI hk_x910_get_state(DWORD idx, void* st) { return filter_xinput(g_orig_x910_get_state, "xinput9_1_0!XInputGetState", _ReturnAddress(), idx, st); }

XInputGetStateFn g_orig_x13_get_state = nullptr;
DWORD WINAPI hk_x13_get_state(DWORD idx, void* st) { return filter_xinput(g_orig_x13_get_state, "xinput1_3!XInputGetState", _ReturnAddress(), idx, st); }

XInputGetStateFn g_orig_x13_get_state_ex = nullptr;
DWORD WINAPI hk_x13_get_state_ex(DWORD idx, void* st) { return filter_xinput(g_orig_x13_get_state_ex, "xinput1_3!#100", _ReturnAddress(), idx, st); }

ViceGetPadStateFn g_orig_vh_get_pad = nullptr;
uint8_t hk_vh_get_pad(void* out)
{
    void* const caller = _ReturnAddress();
    const uint8_t ok = g_orig_vh_get_pad(out);
    if (ok && out && input_gate_active() && !is_allowed_input_caller(caller)) {
        log_gate_block_once("ViceHook!getPadState", caller);
        std::memset(out, 0, 12);
    }
    return ok;
}

GetAsyncKeyStateFn g_orig_u32_async_key = nullptr;
SHORT WINAPI hk_u32_async_key(int vk)
{
    void* const caller = _ReturnAddress();
    if (input_gate_active() && !is_allowed_input_caller(caller)) {
        log_gate_block_once("GetAsyncKeyState", caller);
        return 0;
    }
    return g_orig_u32_async_key(vk);
}

GetKeyStateFn g_orig_u32_key_state = nullptr;
SHORT WINAPI hk_u32_key_state(int vk)
{
    void* const caller = _ReturnAddress();
    if (input_gate_active() && !is_allowed_input_caller(caller)) {
        log_gate_block_once("GetKeyState", caller);
        return 0;
    }
    return g_orig_u32_key_state(vk);
}

GetKeyboardStateFn g_orig_u32_kbd_state = nullptr;
BOOL WINAPI hk_u32_kbd_state(PBYTE ks)
{
    void* const caller = _ReturnAddress();
    if (input_gate_active() && !is_allowed_input_caller(caller)) {
        log_gate_block_once("GetKeyboardState", caller);
        if (ks)
            std::memset(ks, 0, 256);
        return TRUE;
    }
    return g_orig_u32_kbd_state(ks);
}

GetRawInputDataFn g_orig_u32_raw_input = nullptr;
UINT WINAPI hk_u32_raw_input(HRAWINPUT hRaw, UINT uiCmd, LPVOID pData, PUINT pcbSize, UINT cbSizeHeader)
{
    void* const caller = _ReturnAddress();
    if (pData && input_gate_active() && !is_allowed_input_caller(caller)) {
        log_gate_block_once("GetRawInputData", caller);
        return 0;
    }
    const UINT rc = g_orig_u32_raw_input(hRaw, uiCmd, pData, pcbSize, cbSizeHeader);
    if (rc != static_cast<UINT>(-1) && pData && uiCmd == RID_INPUT &&
        rc >= sizeof(RAWINPUTHEADER) + sizeof(RAWMOUSE) &&
        g.wheel_open.load(std::memory_order_relaxed) && fg_is_self()) {
        sniff_raw_mouse_entry(static_cast<RAWINPUT*>(pData), 1u, true);
    }
    return rc;
}

GetRawInputBufferFn g_orig_u32_raw_buf = nullptr;
UINT WINAPI hk_u32_raw_buf(PRAWINPUT pData, PUINT pcbSize, UINT cbSizeHeader)
{
    void* const caller = _ReturnAddress();
    if (pData && input_gate_active() && !is_allowed_input_caller(caller)) {
        log_gate_block_once("GetRawInputBuffer", caller);
        return 0;
    }
    const UINT cap = (pData && pcbSize) ? *pcbSize : 0u;
    const UINT rc = g_orig_u32_raw_buf(pData, pcbSize, cbSizeHeader);
    if (rc != static_cast<UINT>(-1) && rc > 0 && pData && cap >= sizeof(RAWINPUTHEADER) + sizeof(RAWMOUSE) &&
        g.wheel_open.load(std::memory_order_relaxed) && fg_is_self()) {
        const auto* base = reinterpret_cast<const uint8_t*>(pData);
        const uint8_t* end = base + cap;
        PRAWINPUT cur = pData;
        for (UINT i = 0; i < rc; ++i) {
            const auto* cp = reinterpret_cast<const uint8_t*>(cur);
            if (cp < base || cp + sizeof(RAWINPUTHEADER) > end)
                break;
            const DWORD sz = cur->header.dwSize;
            if (sz < sizeof(RAWINPUTHEADER) || cp + sz > end)
                break;
            if (sz >= sizeof(RAWINPUTHEADER) + sizeof(RAWMOUSE))
                sniff_raw_mouse_entry(cur, 2u, true);
            const size_t step = (static_cast<size_t>(sz) + 7u) & ~size_t{7u};
            cur = reinterpret_cast<PRAWINPUT>(const_cast<uint8_t*>(cp + step));
        }
    }
    return rc;
}

HidDGetInputReportFn g_orig_hidd_input_rep = nullptr;
BOOLEAN WINAPI hk_hidd_input_rep(HANDLE h, PVOID buf, ULONG len)
{
    void* const caller = _ReturnAddress();
    const BOOLEAN ok = g_orig_hidd_input_rep(h, buf, len);
    if (ok && buf && input_gate_active() && !is_allowed_input_caller(caller)) {
        uint16_t vid = 0, pid = 0;
        lookup_or_probe_hid_handle(h, len, vid, pid, true);
        log_gate_block_once("HidD_GetInputReport", caller);
        neutralize_hid_report(static_cast<uint8_t*>(buf), static_cast<size_t>(len), vid, pid);
    }
    return ok;
}

JoyGetPosFn g_orig_mm_joy_pos = nullptr;
UINT WINAPI hk_mm_joy_pos(UINT id, JoyInfo* ji)
{
    void* const caller = _ReturnAddress();
    const UINT rc = g_orig_mm_joy_pos(id, ji);
    if (rc == 0 && ji && input_gate_active() && !is_allowed_input_caller(caller)) {
        log_gate_block_once("joyGetPos", caller);
        ji->wXpos = 32768u;
        ji->wYpos = 32768u;
        ji->wZpos = 32768u;
        ji->wButtons = 0u;
    }
    return rc;
}

JoyGetPosExFn g_orig_mm_joy_pos_ex = nullptr;
UINT WINAPI hk_mm_joy_pos_ex(UINT id, JoyInfoEx* ji)
{
    void* const caller = _ReturnAddress();
    const UINT rc = g_orig_mm_joy_pos_ex(id, ji);
    if (rc == 0 && ji && input_gate_active() && !is_allowed_input_caller(caller)) {
        log_gate_block_once("joyGetPosEx", caller);
        ji->dwXpos = 32768u;
        ji->dwYpos = 32768u;
        ji->dwZpos = 32768u;
        ji->dwRpos = 32768u;
        ji->dwUpos = 32768u;
        ji->dwVpos = 32768u;
        ji->dwButtons = 0u;
        ji->dwButtonNumber = 0u;
        ji->dwPOV = 0xFFFFu;
    }
    return rc;
}

GetAsyncKeyStateFn g_orig_w32u_async_key = nullptr;
SHORT WINAPI hk_w32u_async_key(int vk)
{
    void* const caller = _ReturnAddress();
    if (input_gate_active() && !is_allowed_input_caller(caller)) {
        log_gate_block_once("NtUserGetAsyncKeyState", caller);
        return 0;
    }
    return g_orig_w32u_async_key(vk);
}

BOOLEAN WINAPI hk_hidd_get_attrs(HANDLE h, HidAttributes* attr)
{
    const BOOLEAN ok = g_orig_hidd_get_attrs(h, attr);
    if (ok && attr)
        record_hid_handle(h, true, attr->VendorID, attr->ProductID);
    return ok;
}

HidDGetPpdFn g_orig_hidd_get_ppd = nullptr;
BOOLEAN WINAPI hk_hidd_get_ppd(HANDLE h, void** ppd)
{
    const BOOLEAN ok = g_orig_hidd_get_ppd(h, ppd);
    if (ok) {
        uint16_t vid = 0, pid = 0;
        if (!lookup_or_probe_hid_handle(h, 64, vid, pid, true))
            record_hid_handle(h, true, 0, 0);
    }
    return ok;
}

void sniff_sony_hid_report(const uint8_t* buf, size_t len, uint16_t vid, uint16_t pid);

ReadFileFn g_orig_kb_read_file = nullptr;
BOOL WINAPI hk_kb_read_file(HANDLE hFile, LPVOID lpBuffer, DWORD nBytes, LPDWORD lpRead, LPOVERLAPPED lpOv)
{
    void* const caller = _ReturnAddress();
    const bool blocked_caller = !is_allowed_input_caller(caller);
    uint16_t vid = 0, pid = 0;
    bool is_hid = false;
    if (blocked_caller && nBytes > 0 && nBytes <= 8192) {
        // DS4 Bluetooth caps.InputReportByteLength is 547 bytes (larger than 256!).
        // Track OVERLAPPED reads even before the wheel opens so in-flight reads are caught on completion.
        is_hid = lookup_or_probe_hid_handle(hFile, nBytes, vid, pid, input_gate_active());
        if (is_hid && lpOv && lpBuffer)
            record_pending_ov(lpOv, hFile, lpBuffer, nBytes);
    }
    const BOOL ok = g_orig_kb_read_file(hFile, lpBuffer, nBytes, lpRead, lpOv);
    if (ok && is_hid && lpBuffer) {
        size_t got = (lpRead && *lpRead > 0) ? static_cast<size_t>(*lpRead) : 0u;
        if (got == 0 && lpOv && lpOv->InternalHigh > 0)
            got = static_cast<size_t>(lpOv->InternalHigh);
        if (got >= 10)
            sniff_sony_hid_report(static_cast<const uint8_t*>(lpBuffer), got, vid, pid);
        if (input_gate_active()) {
            if (got == 0)
                got = static_cast<size_t>(nBytes);
            log_gate_block_once("HID ReadFile", caller);
            neutralize_hid_report(static_cast<uint8_t*>(lpBuffer), got, vid, pid);
        }
    }
    return ok;
}

GetOverlappedResultFn g_orig_kb_get_ov = nullptr;
BOOL WINAPI hk_kb_get_ov(HANDLE hFile, LPOVERLAPPED lpOv, LPDWORD lpTransferred, BOOL bWait)
{
    void* const caller = _ReturnAddress();
    const BOOL ok = g_orig_kb_get_ov(hFile, lpOv, lpTransferred, bWait);
    if (ok && lpOv && !is_allowed_input_caller(caller)) {
        HANDLE rec_h = nullptr;
        uint8_t* rec_buf = nullptr;
        DWORD rec_cap = 0;
        if (consume_pending_ov(lpOv, rec_h, rec_buf, rec_cap) && rec_buf) {
            uint16_t vid = 0, pid = 0;
            lookup_or_probe_hid_handle(rec_h ? rec_h : hFile, rec_cap, vid, pid, false);
            const size_t got = (lpTransferred && *lpTransferred > 0) ? static_cast<size_t>(*lpTransferred) : static_cast<size_t>(rec_cap);
            if (got >= 10)
                sniff_sony_hid_report(rec_buf, got, vid, pid);
            if (input_gate_active()) {
                log_gate_block_once("HID GetOverlappedResult", caller);
                neutralize_hid_report(rec_buf, got, vid, pid);
            }
        }
    }
    return ok;
}

GetOverlappedResultExFn g_orig_kb_get_ov_ex = nullptr;
BOOL WINAPI hk_kb_get_ov_ex(HANDLE hFile, LPOVERLAPPED lpOv, LPDWORD lpTransferred, DWORD dwMs, BOOL bAlert)
{
    void* const caller = _ReturnAddress();
    const BOOL ok = g_orig_kb_get_ov_ex(hFile, lpOv, lpTransferred, dwMs, bAlert);
    if (ok && lpOv && !is_allowed_input_caller(caller)) {
        HANDLE rec_h = nullptr;
        uint8_t* rec_buf = nullptr;
        DWORD rec_cap = 0;
        if (consume_pending_ov(lpOv, rec_h, rec_buf, rec_cap) && rec_buf) {
            uint16_t vid = 0, pid = 0;
            lookup_or_probe_hid_handle(rec_h ? rec_h : hFile, rec_cap, vid, pid, false);
            const size_t got = (lpTransferred && *lpTransferred > 0) ? static_cast<size_t>(*lpTransferred) : static_cast<size_t>(rec_cap);
            if (got >= 10)
                sniff_sony_hid_report(rec_buf, got, vid, pid);
            if (input_gate_active()) {
                log_gate_block_once("HID GetOverlappedResultEx", caller);
                neutralize_hid_report(rec_buf, got, vid, pid);
            }
        }
    }
    return ok;
}

NtReadFileFn g_orig_nt_read_file = nullptr;
LONG NTAPI hk_nt_read_file(HANDLE hFile, HANDLE hEvent, void* apc, void* apcCtx, NtIoStatusBlock* iosb,
                           void* buf, ULONG len, LARGE_INTEGER* off, PULONG key)
{
    void* const caller = _ReturnAddress();
    const LONG st = g_orig_nt_read_file(hFile, hEvent, apc, apcCtx, iosb, buf, len, off, key);
    if (st == 0 && buf && len > 0 && len <= 8192 && !is_allowed_input_caller(caller)) {
        uint16_t vid = 0, pid = 0;
        if (lookup_or_probe_hid_handle(hFile, len, vid, pid, input_gate_active())) {
            const size_t got = (iosb && iosb->Information > 0) ? static_cast<size_t>(iosb->Information) : static_cast<size_t>(len);
            if (got >= 10)
                sniff_sony_hid_report(static_cast<const uint8_t*>(buf), got, vid, pid);
            if (input_gate_active()) {
                log_gate_block_once("HID NtReadFile", caller);
                neutralize_hid_report(static_cast<uint8_t*>(buf), got, vid, pid);
            }
        }
    }
    return st;
}

HidPGetUsagesFn g_orig_hid_usages = nullptr;
LONG WINAPI hk_hid_usages(int rt, uint16_t page, uint16_t lc, uint16_t* list, uint32_t* len, void* ppd, char* rep, uint32_t rlen)
{
    void* const caller = _ReturnAddress();
    if (input_gate_active() && !is_allowed_input_caller(caller)) {
        log_gate_block_once("HidP_GetUsages", caller);
        if (len)
            *len = 0;
        return 0x00110000L; // HIDP_STATUS_SUCCESS (0 buttons pressed)
    }
    return g_orig_hid_usages(rt, page, lc, list, len, ppd, rep, rlen);
}

HidPGetUsageValueFn g_orig_hid_usage_val = nullptr;
LONG WINAPI hk_hid_usage_val(int rt, uint16_t page, uint16_t lc, uint16_t usage, uint32_t* val, void* ppd, char* rep, uint32_t rlen)
{
    void* const caller = _ReturnAddress();
    if (input_gate_active() && !is_allowed_input_caller(caller)) {
        log_gate_block_once("HidP_GetUsageValue", caller);
        if (val)
            *val = (page == 0x01u && usage == 0x39u) ? 8u : 0u;
        return static_cast<LONG>(0xC0110004u); // HIDP_STATUS_USAGE_NOT_FOUND
    }
    return g_orig_hid_usage_val(rt, page, lc, usage, val, ppd, rep, rlen);
}

SdlGpBtnFn g_orig_sdl_gp_btn = nullptr;
SdlGpBtnFn g_direct_sdl_gp_btn = nullptr;
uint8_t hk_sdl_gp_btn(void* gp, int btn)
{
    void* const caller = _ReturnAddress();
    if (input_gate_active()) {
        if (!is_allowed_input_caller(caller)) {
            log_gate_block_once("SDL_GetGamepadButton", caller);
            return 0;
        }
        if (g_direct_sdl_gp_btn)
            return g_direct_sdl_gp_btn(gp, btn);
    }
    return g_orig_sdl_gp_btn(gp, btn);
}

SdlGpAxisFn g_orig_sdl_gp_axis = nullptr;
SdlGpAxisFn g_direct_sdl_gp_axis = nullptr;
int16_t hk_sdl_gp_axis(void* gp, int axis)
{
    void* const caller = _ReturnAddress();
    if (input_gate_active()) {
        if (!is_allowed_input_caller(caller)) {
            log_gate_block_once("SDL_GetGamepadAxis", caller);
            return 0;
        }
        if (g_direct_sdl_gp_axis)
            return g_direct_sdl_gp_axis(gp, axis);
    }
    return g_orig_sdl_gp_axis(gp, axis);
}

SdlJoyBtnFn g_orig_sdl_joy_btn = nullptr;
SdlJoyBtnFn g_direct_sdl_joy_btn = nullptr;
uint8_t hk_sdl_joy_btn(void* joy, int btn)
{
    void* const caller = _ReturnAddress();
    if (input_gate_active()) {
        if (!is_allowed_input_caller(caller)) {
            log_gate_block_once("SDL_GetJoystickButton", caller);
            return 0;
        }
        if (g_direct_sdl_joy_btn)
            return g_direct_sdl_joy_btn(joy, btn);
    }
    return g_orig_sdl_joy_btn(joy, btn);
}

SdlJoyAxisFn g_orig_sdl_joy_axis = nullptr;
SdlJoyAxisFn g_direct_sdl_joy_axis = nullptr;
int16_t hk_sdl_joy_axis(void* joy, int axis)
{
    void* const caller = _ReturnAddress();
    if (input_gate_active()) {
        if (!is_allowed_input_caller(caller)) {
            log_gate_block_once("SDL_GetJoystickAxis", caller);
            return 0;
        }
        if (g_direct_sdl_joy_axis)
            return g_direct_sdl_joy_axis(joy, axis);
    }
    return g_orig_sdl_joy_axis(joy, axis);
}

SdlJoyHatFn g_orig_sdl_joy_hat = nullptr;
SdlJoyHatFn g_direct_sdl_joy_hat = nullptr;
uint8_t hk_sdl_joy_hat(void* joy, int hat)
{
    void* const caller = _ReturnAddress();
    if (input_gate_active()) {
        if (!is_allowed_input_caller(caller)) {
            log_gate_block_once("SDL_GetJoystickHat", caller);
            return 0;
        }
        if (g_direct_sdl_joy_hat)
            return g_direct_sdl_joy_hat(joy, hat);
    }
    return g_orig_sdl_joy_hat(joy, hat);
}

SdlKbdStateFn g_orig_sdl_kbd_state = nullptr;
SdlKbdStateFn g_direct_sdl_kbd_state = nullptr;
const uint8_t* hk_sdl_kbd_state(int* numkeys)
{
    static const uint8_t kZeroKeys[512]{};
    void* const caller = _ReturnAddress();
    if (input_gate_active()) {
        if (!is_allowed_input_caller(caller)) {
            log_gate_block_once("SDL_GetKeyboardState", caller);
            if (numkeys)
                *numkeys = 512;
            return kZeroKeys;
        }
        if (g_direct_sdl_kbd_state)
            return g_direct_sdl_kbd_state(numkeys);
    }
    return g_orig_sdl_kbd_state(numkeys);
}

void install_input_gate_hooks()
{
    std::lock_guard lk(g_gate.mtx);
    refresh_allowlist_locked();
    const int before = g_gate.hooked_cnt;
    const int before_bp = g_gate.bypass_cnt;

    if (HMODULE m = GetModuleHandleW(L"xinput1_4.dll")) {
        install_near_hook_locked(g_gate.x14_get_state, reinterpret_cast<void*>(GetProcAddress(m, "XInputGetState")),
                                 reinterpret_cast<void*>(&hk_x14_get_state), reinterpret_cast<void**>(&g_orig_x14_get_state));
        install_near_hook_locked(g_gate.x14_get_state_ex, reinterpret_cast<void*>(GetProcAddress(m, MAKEINTRESOURCEA(100))),
                                 reinterpret_cast<void*>(&hk_x14_get_state_ex), reinterpret_cast<void**>(&g_orig_x14_get_state_ex));
        install_near_hook_locked(g_gate.x14_raw_state, reinterpret_cast<void*>(GetProcAddress(m, "vise_xinput_get_raw_state")),
                                 reinterpret_cast<void*>(&hk_x14_raw_state), reinterpret_cast<void**>(&g_orig_x14_raw_state));
        install_near_hook_locked(g_gate.x14_compat_state, reinterpret_cast<void*>(GetProcAddress(m, "vise_xinput_get_compat_state")),
                                 reinterpret_cast<void*>(&hk_x14_compat_state), reinterpret_cast<void**>(&g_orig_x14_compat_state));
    }
    if (HMODULE m = GetModuleHandleW(L"xinput9_1_0.dll")) {
        install_near_hook_locked(g_gate.x910_get_state, reinterpret_cast<void*>(GetProcAddress(m, "XInputGetState")),
                                 reinterpret_cast<void*>(&hk_x910_get_state), reinterpret_cast<void**>(&g_orig_x910_get_state));
    }
    if (HMODULE m = GetModuleHandleW(L"xinput1_3.dll")) {
        install_near_hook_locked(g_gate.x13_get_state, reinterpret_cast<void*>(GetProcAddress(m, "XInputGetState")),
                                 reinterpret_cast<void*>(&hk_x13_get_state), reinterpret_cast<void**>(&g_orig_x13_get_state));
        install_near_hook_locked(g_gate.x13_get_state_ex, reinterpret_cast<void*>(GetProcAddress(m, MAKEINTRESOURCEA(100))),
                                 reinterpret_cast<void*>(&hk_x13_get_state_ex), reinterpret_cast<void**>(&g_orig_x13_get_state_ex));
    }
    if (HMODULE m = GetModuleHandleW(L"ViceHook.dll")) {
        install_near_hook_locked(g_gate.vh_get_pad, reinterpret_cast<void*>(GetProcAddress(m, "getPadState")),
                                 reinterpret_cast<void*>(&hk_vh_get_pad), reinterpret_cast<void**>(&g_orig_vh_get_pad));
    }
    if (HMODULE m = GetModuleHandleW(L"user32.dll")) {
        install_near_hook_locked(g_gate.u32_async_key, reinterpret_cast<void*>(GetProcAddress(m, "GetAsyncKeyState")),
                                 reinterpret_cast<void*>(&hk_u32_async_key), reinterpret_cast<void**>(&g_orig_u32_async_key));
        install_near_hook_locked(g_gate.u32_key_state, reinterpret_cast<void*>(GetProcAddress(m, "GetKeyState")),
                                 reinterpret_cast<void*>(&hk_u32_key_state), reinterpret_cast<void**>(&g_orig_u32_key_state));
        install_slot_hook_locked(g_gate.u32_kbd_state, nullptr, reinterpret_cast<void*>(GetProcAddress(m, "GetKeyboardState")),
                                 reinterpret_cast<void*>(&hk_u32_kbd_state), reinterpret_cast<void**>(&g_orig_u32_kbd_state));
        install_slot_hook_locked(g_gate.u32_raw_input, nullptr, reinterpret_cast<void*>(GetProcAddress(m, "GetRawInputData")),
                                 reinterpret_cast<void*>(&hk_u32_raw_input), reinterpret_cast<void**>(&g_orig_u32_raw_input));
        install_near_hook_locked(g_gate.u32_raw_buf, reinterpret_cast<void*>(GetProcAddress(m, "GetRawInputBuffer")),
                                 reinterpret_cast<void*>(&hk_u32_raw_buf), reinterpret_cast<void**>(&g_orig_u32_raw_buf));
    }
    if (HMODULE m = GetModuleHandleW(L"win32u.dll")) {
        install_near_hook_locked(g_gate.w32u_async_key, reinterpret_cast<void*>(GetProcAddress(m, "NtUserGetAsyncKeyState")),
                                 reinterpret_cast<void*>(&hk_w32u_async_key), reinterpret_cast<void**>(&g_orig_w32u_async_key));
    }
    if (HMODULE m = GetModuleHandleW(L"hid.dll")) {
        install_near_hook_locked(g_gate.hid_usages, reinterpret_cast<void*>(GetProcAddress(m, "HidP_GetUsages")),
                                 reinterpret_cast<void*>(&hk_hid_usages), reinterpret_cast<void**>(&g_orig_hid_usages));
        install_near_hook_locked(g_gate.hid_usage_val, reinterpret_cast<void*>(GetProcAddress(m, "HidP_GetUsageValue")),
                                 reinterpret_cast<void*>(&hk_hid_usage_val), reinterpret_cast<void**>(&g_orig_hid_usage_val));
        install_near_hook_locked(g_gate.hidd_get_attrs, reinterpret_cast<void*>(GetProcAddress(m, "HidD_GetAttributes")),
                                 reinterpret_cast<void*>(&hk_hidd_get_attrs), reinterpret_cast<void**>(&g_orig_hidd_get_attrs));
        install_near_hook_locked(g_gate.hidd_get_ppd, reinterpret_cast<void*>(GetProcAddress(m, "HidD_GetPreparsedData")),
                                 reinterpret_cast<void*>(&hk_hidd_get_ppd), reinterpret_cast<void**>(&g_orig_hidd_get_ppd));
        install_near_hook_locked(g_gate.hidd_input_rep, reinterpret_cast<void*>(GetProcAddress(m, "HidD_GetInputReport")),
                                 reinterpret_cast<void*>(&hk_hidd_input_rep), reinterpret_cast<void**>(&g_orig_hidd_input_rep));
    }
    if (HMODULE m = GetModuleHandleW(L"winmm.dll")) {
        install_near_hook_locked(g_gate.mm_joy_pos, reinterpret_cast<void*>(GetProcAddress(m, "joyGetPos")),
                                 reinterpret_cast<void*>(&hk_mm_joy_pos), reinterpret_cast<void**>(&g_orig_mm_joy_pos));
        install_near_hook_locked(g_gate.mm_joy_pos_ex, reinterpret_cast<void*>(GetProcAddress(m, "joyGetPosEx")),
                                 reinterpret_cast<void*>(&hk_mm_joy_pos_ex), reinterpret_cast<void**>(&g_orig_mm_joy_pos_ex));
    }
    if (HMODULE m = GetModuleHandleW(L"kernelbase.dll")) {
        install_near_hook_locked(g_gate.kb_read_file, reinterpret_cast<void*>(GetProcAddress(m, "ReadFile")),
                                 reinterpret_cast<void*>(&hk_kb_read_file), reinterpret_cast<void**>(&g_orig_kb_read_file));
        install_near_hook_locked(g_gate.kb_get_ov, reinterpret_cast<void*>(GetProcAddress(m, "GetOverlappedResult")),
                                 reinterpret_cast<void*>(&hk_kb_get_ov), reinterpret_cast<void**>(&g_orig_kb_get_ov));
        install_near_hook_locked(g_gate.kb_get_ov_ex, reinterpret_cast<void*>(GetProcAddress(m, "GetOverlappedResultEx")),
                                 reinterpret_cast<void*>(&hk_kb_get_ov_ex), reinterpret_cast<void**>(&g_orig_kb_get_ov_ex));
    }
    if (HMODULE m = GetModuleHandleW(L"ntdll.dll")) {
        install_near_hook_locked(g_gate.nt_read_file, reinterpret_cast<void*>(GetProcAddress(m, "NtReadFile")),
                                 reinterpret_cast<void*>(&hk_nt_read_file), reinterpret_cast<void**>(&g_orig_nt_read_file));
    }
    if (HMODULE m = GetModuleHandleW(L"SDL3.dll")) {
        install_slot_hook_locked(g_gate.sdl_gp_btn, m, reinterpret_cast<void*>(GetProcAddress(m, "SDL_GetGamepadButton")),
                                 reinterpret_cast<void*>(&hk_sdl_gp_btn), reinterpret_cast<void**>(&g_orig_sdl_gp_btn),
                                 reinterpret_cast<void**>(&g_direct_sdl_gp_btn));
        install_slot_hook_locked(g_gate.sdl_gp_axis, m, reinterpret_cast<void*>(GetProcAddress(m, "SDL_GetGamepadAxis")),
                                 reinterpret_cast<void*>(&hk_sdl_gp_axis), reinterpret_cast<void**>(&g_orig_sdl_gp_axis),
                                 reinterpret_cast<void**>(&g_direct_sdl_gp_axis));
        install_slot_hook_locked(g_gate.sdl_joy_btn, m, reinterpret_cast<void*>(GetProcAddress(m, "SDL_GetJoystickButton")),
                                 reinterpret_cast<void*>(&hk_sdl_joy_btn), reinterpret_cast<void**>(&g_orig_sdl_joy_btn),
                                 reinterpret_cast<void**>(&g_direct_sdl_joy_btn));
        install_slot_hook_locked(g_gate.sdl_joy_axis, m, reinterpret_cast<void*>(GetProcAddress(m, "SDL_GetJoystickAxis")),
                                 reinterpret_cast<void*>(&hk_sdl_joy_axis), reinterpret_cast<void**>(&g_orig_sdl_joy_axis),
                                 reinterpret_cast<void**>(&g_direct_sdl_joy_axis));
        install_slot_hook_locked(g_gate.sdl_joy_hat, m, reinterpret_cast<void*>(GetProcAddress(m, "SDL_GetJoystickHat")),
                                 reinterpret_cast<void*>(&hk_sdl_joy_hat), reinterpret_cast<void**>(&g_orig_sdl_joy_hat),
                                 reinterpret_cast<void**>(&g_direct_sdl_joy_hat));
        install_slot_hook_locked(g_gate.sdl_kbd_state, m, reinterpret_cast<void*>(GetProcAddress(m, "SDL_GetKeyboardState")),
                                 reinterpret_cast<void*>(&hk_sdl_kbd_state), reinterpret_cast<void**>(&g_orig_sdl_kbd_state),
                                 reinterpret_cast<void**>(&g_direct_sdl_kbd_state));
    }

    // Wrap any hijacked IAT input entries in main exe (vodka.exe) & SDL3.dll (e.g. Menyoo snooping)
    install_host_iat_bypasses_for_module_locked(GetModuleHandleW(nullptr));
    install_host_iat_bypasses_for_module_locked(GetModuleHandleW(L"SDL3.dll"));

    if (!g_gate.logged_once || g_gate.hooked_cnt != before || g_gate.bypass_cnt != before_bp) {
        g_gate.logged_once = true;
        plog(VISE_LOG_INFO, "vi-emotes-pose: universal mod input gate ready (%d hooks, %d iat bypasses, %d allowed modules)",
             g_gate.hooked_cnt, g_gate.bypass_cnt, g_gate.allow_cnt.load(std::memory_order_relaxed));
    }
}

// ---------------------------------------------------------------------------
// Direct SDL3 + XInput hardware gamepad bridge (PS4/PS5 DualShock/DualSense + Xbox)
// Reads physical buttons directly from SDL3.dll (used by larp-znver5.exe) and
// XInput, unaffected by vise-menu or GTA PAD:: control disabling, and pushes
// the 16-bit button bitmask to vi_emotes.luau only on state transitions.
// ---------------------------------------------------------------------------

enum PadBit : uint32_t {
    kPadDpadUp    = 1u << 0,
    kPadDpadDown  = 1u << 1,
    kPadDpadLeft  = 1u << 2,
    kPadDpadRight = 1u << 3,
    kPadA         = 1u << 4,  // Cross / A
    kPadB         = 1u << 5,  // Circle / B
    kPadX         = 1u << 6,  // Square / X
    kPadY         = 1u << 7,  // Triangle / Y
    kPadLB        = 1u << 8,  // L1 / LB
    kPadRB        = 1u << 9,  // R1 / RB
    kPadLT        = 1u << 10, // L2 / LT
    kPadRT        = 1u << 11, // R2 / RT
    kPadLS        = 1u << 12, // L3 / LS
    kPadRS        = 1u << 13, // R3 / RS
    kPadBack      = 1u << 14, // Share / View
    kPadTouchpad  = 1u << 15, // Touchpad click
};

struct RawXInputGamepad {
    WORD wButtons;
    BYTE bLeftTrigger;
    BYTE bRightTrigger;
    SHORT sThumbLX;
    SHORT sThumbLY;
    SHORT sThumbRX;
    SHORT sThumbRY;
};

struct RawXInputState {
    DWORD dwPacketNumber;
    RawXInputGamepad Gamepad;
};

struct PadBridge {
    using SdlWasInitFn = uint32_t(__cdecl*)(uint32_t);
    using SdlGetGamepadsFn = uint32_t*(__cdecl*)(int*);
    using SdlGetGamepadFromIdFn = void*(__cdecl*)(uint32_t);
    using SdlOpenGamepadFn = void*(__cdecl*)(uint32_t);
    using SdlCloseGamepadFn = void(__cdecl*)(void*);
    using SdlLockJoysticksFn = void(__cdecl*)();
    using SdlUnlockJoysticksFn = void(__cdecl*)();
    using SdlFreeFn = void(__cdecl*)(void*);

    HMODULE sdl_mod = nullptr;
    SdlWasInitFn sdl_was_init = nullptr;
    SdlGetGamepadsFn sdl_get_gamepads = nullptr;
    SdlGetGamepadFromIdFn sdl_get_gp_from_id = nullptr;
    SdlOpenGamepadFn sdl_open_gp = nullptr;
    SdlCloseGamepadFn sdl_close_gp = nullptr;
    SdlGpBtnFn sdl_get_btn = nullptr;
    SdlGpAxisFn sdl_get_axis = nullptr;
    SdlLockJoysticksFn sdl_lock = nullptr;
    SdlUnlockJoysticksFn sdl_unlock = nullptr;
    SdlFreeFn sdl_free = nullptr;

    uint32_t owned_id = 0;
    void* owned_gp = nullptr;

    bool logged_ready = false;
    int diag_logs = 0;
    double diag_t = 0.0;
    uint32_t dbg_was_init = 0;
    int dbg_count = -1;
    bool dbg_gp_null = false;
    bool synced_once = false;
    bool last_has = false;
    uint32_t last_mask = 0;
    double probe_t = 0.0;
    std::atomic<uint32_t> hid_mask{0};
    std::atomic<uint64_t> hid_last_ms{0};
    bool hid_was_live = false;
    int hid_logs = 0;
};

PadBridge g_pad;

void sniff_sony_hid_report(const uint8_t* buf, size_t len, uint16_t vid, uint16_t pid)
{
    if (!buf || len < 10)
        return;
    const bool is_sony = (vid == 0x054Cu);
    const bool is_dualsense = is_sony && (pid == 0x0CE6u || pid == 0x0DF2u);
    const uint8_t rid = buf[0];
    size_t off = 0;
    if (is_dualsense && rid == 0x31u && len >= 12) {
        off = 9; // DualSense Bluetooth report 0x31
    } else if (is_dualsense && rid == 0x01u && len >= 11) {
        off = 8; // DualSense USB report 0x01
    } else if ((is_sony || rid == 0x11u) && rid == 0x11u && len >= 12) {
        off = 7; // DualShock 4 Bluetooth extended report 0x11
    } else if (is_sony && rid == 0x01u && len >= 10) {
        off = 5; // DualShock 4 USB / basic report 0x01
    } else {
        return;
    }
    const uint8_t b0 = buf[off];
    const uint8_t b1 = buf[off + 1];
    const uint8_t b2 = buf[off + 2];
    const uint8_t hat = b0 & 0x0Fu;
    uint32_t m = 0;
    if (hat == 0 || hat == 1 || hat == 7) m |= kPadDpadUp;
    if (hat == 1 || hat == 2 || hat == 3) m |= kPadDpadRight;
    if (hat == 3 || hat == 4 || hat == 5) m |= kPadDpadDown;
    if (hat == 5 || hat == 6 || hat == 7) m |= kPadDpadLeft;
    if (b0 & 0x10u) m |= kPadX;        // Square
    if (b0 & 0x20u) m |= kPadA;        // Cross
    if (b0 & 0x40u) m |= kPadB;        // Circle
    if (b0 & 0x80u) m |= kPadY;        // Triangle
    if (b1 & 0x01u) m |= kPadLB;       // L1
    if (b1 & 0x02u) m |= kPadRB;       // R1
    if (b1 & 0x04u) m |= kPadLT;       // L2
    if (b1 & 0x08u) m |= kPadRT;       // R2
    if (b1 & 0x10u) m |= kPadBack;     // Share / Create
    if (b1 & 0x40u) m |= kPadLS;       // L3
    if (b1 & 0x80u) m |= kPadRS;       // R3
    if (b2 & 0x02u) m |= kPadTouchpad; // Touchpad click
    g_pad.hid_mask.store(m, std::memory_order_release);
    g_pad.hid_last_ms.store(GetTickCount64(), std::memory_order_release);
}

void resolve_sdl3_pad_api()
{
    HMODULE mod = GetModuleHandleW(L"SDL3.dll");
    if (!mod || mod == g_pad.sdl_mod)
        return;
    g_pad.sdl_mod = mod;
    g_pad.sdl_was_init = reinterpret_cast<PadBridge::SdlWasInitFn>(GetProcAddress(mod, "SDL_WasInit"));
    g_pad.sdl_get_gamepads = reinterpret_cast<PadBridge::SdlGetGamepadsFn>(GetProcAddress(mod, "SDL_GetGamepads"));
    g_pad.sdl_get_gp_from_id = reinterpret_cast<PadBridge::SdlGetGamepadFromIdFn>(GetProcAddress(mod, "SDL_GetGamepadFromID"));
    g_pad.sdl_open_gp = reinterpret_cast<PadBridge::SdlOpenGamepadFn>(GetProcAddress(mod, "SDL_OpenGamepad"));
    g_pad.sdl_close_gp = reinterpret_cast<PadBridge::SdlCloseGamepadFn>(GetProcAddress(mod, "SDL_CloseGamepad"));
    g_pad.sdl_get_btn = reinterpret_cast<SdlGpBtnFn>(GetProcAddress(mod, "SDL_GetGamepadButton"));
    g_pad.sdl_get_axis = reinterpret_cast<SdlGpAxisFn>(GetProcAddress(mod, "SDL_GetGamepadAxis"));
    g_pad.sdl_lock = reinterpret_cast<PadBridge::SdlLockJoysticksFn>(GetProcAddress(mod, "SDL_LockJoysticks"));
    g_pad.sdl_unlock = reinterpret_cast<PadBridge::SdlUnlockJoysticksFn>(GetProcAddress(mod, "SDL_UnlockJoysticks"));
    g_pad.sdl_free = reinterpret_cast<PadBridge::SdlFreeFn>(GetProcAddress(mod, "SDL_free"));
}

void reset_pad_bridge_sync()
{
    g_pad.synced_once = false;
}

uint32_t read_sdl3_pad(bool& found)
{
    found = false;
    g_pad.dbg_was_init = 0;
    g_pad.dbg_count = -1;
    g_pad.dbg_gp_null = false;
    SdlGpBtnFn get_btn = g_direct_sdl_gp_btn ? g_direct_sdl_gp_btn
                       : (g_orig_sdl_gp_btn ? g_orig_sdl_gp_btn : g_pad.sdl_get_btn);
    SdlGpAxisFn get_axis = g_direct_sdl_gp_axis ? g_direct_sdl_gp_axis
                         : (g_orig_sdl_gp_axis ? g_orig_sdl_gp_axis : g_pad.sdl_get_axis);
    if (!g_pad.sdl_get_gamepads || !get_btn || !get_axis || !g_pad.sdl_free)
        return 0;
    constexpr uint32_t kSdlInitPadOrJoy = 0x00002200u; // SDL_INIT_GAMEPAD | SDL_INIT_JOYSTICK
    if (g_pad.sdl_was_init) {
        g_pad.dbg_was_init = g_pad.sdl_was_init(kSdlInitPadOrJoy);
        if ((g_pad.dbg_was_init & kSdlInitPadOrJoy) == 0)
            return 0;
    }

    int count = 0;
    uint32_t* ids = g_pad.sdl_get_gamepads(&count);
    g_pad.dbg_count = count;
    if (!ids || count <= 0) {
        if (ids)
            g_pad.sdl_free(ids);
        if (g_pad.owned_gp && g_pad.sdl_close_gp) {
            g_pad.sdl_close_gp(g_pad.owned_gp);
            g_pad.owned_gp = nullptr;
            g_pad.owned_id = 0;
        }
        return 0;
    }

    uint32_t mask = 0;
    uint32_t need_open_id = 0;
    bool owned_still_present = false;
    if (g_pad.sdl_lock)
        g_pad.sdl_lock();
    for (int i = 0; i < count; ++i) {
        const uint32_t id = ids[i];
        if (id == g_pad.owned_id)
            owned_still_present = true;
        void* gp = g_pad.sdl_get_gp_from_id ? g_pad.sdl_get_gp_from_id(id) : nullptr;
        if (!gp && id == g_pad.owned_id)
            gp = g_pad.owned_gp;
        if (!gp) {
            g_pad.dbg_gp_null = true;
            if (need_open_id == 0)
                need_open_id = id;
            continue;
        }
        found = true;
        if (get_btn(gp, 11)) mask |= kPadDpadUp;
        if (get_btn(gp, 12)) mask |= kPadDpadDown;
        if (get_btn(gp, 13)) mask |= kPadDpadLeft;
        if (get_btn(gp, 14)) mask |= kPadDpadRight;
        if (get_btn(gp, 0))  mask |= kPadA;
        if (get_btn(gp, 1))  mask |= kPadB;
        if (get_btn(gp, 2))  mask |= kPadX;
        if (get_btn(gp, 3))  mask |= kPadY;
        if (get_btn(gp, 9))  mask |= kPadLB;
        if (get_btn(gp, 10)) mask |= kPadRB;
        if (get_btn(gp, 7))  mask |= kPadLS;
        if (get_btn(gp, 8))  mask |= kPadRS;
        if (get_btn(gp, 4))  mask |= kPadBack;
        if (get_btn(gp, 20)) mask |= kPadTouchpad;
        if (get_axis(gp, 4) > 12000) mask |= kPadLT;
        if (get_axis(gp, 5) > 12000) mask |= kPadRT;
    }
    if (g_pad.sdl_unlock)
        g_pad.sdl_unlock();
    g_pad.sdl_free(ids);

    if (g_pad.owned_gp && !owned_still_present && g_pad.sdl_close_gp) {
        g_pad.sdl_close_gp(g_pad.owned_gp);
        g_pad.owned_gp = nullptr;
        g_pad.owned_id = 0;
    }
    if (!found && need_open_id != 0 && !g_pad.owned_gp && g_pad.sdl_open_gp) {
        void* gp = g_pad.sdl_open_gp(need_open_id);
        if (gp) {
            g_pad.owned_id = need_open_id;
            g_pad.owned_gp = gp;
        }
    }
    return mask;
}

uint32_t read_xinput_pad(bool& found)
{
    found = false;
    XInputGetStateFn fn = g_orig_x14_get_state ? g_orig_x14_get_state
                        : (g_orig_x910_get_state ? g_orig_x910_get_state : g_orig_x13_get_state);
    if (!fn) {
        HMODULE xm = GetModuleHandleW(L"xinput1_4.dll");
        if (!xm)
            xm = GetModuleHandleW(L"xinput9_1_0.dll");
        if (!xm)
            xm = GetModuleHandleW(L"xinput1_3.dll");
        if (xm)
            fn = reinterpret_cast<XInputGetStateFn>(GetProcAddress(xm, "XInputGetState"));
    }
    if (!fn)
        return 0;

    uint32_t mask = 0;
    for (DWORD i = 0; i < 4; ++i) {
        RawXInputState st{};
        if (fn(i, &st) != ERROR_SUCCESS)
            continue;
        found = true;
        const WORD b = st.Gamepad.wButtons;
        if (b & 0x0001) mask |= kPadDpadUp;
        if (b & 0x0002) mask |= kPadDpadDown;
        if (b & 0x0004) mask |= kPadDpadLeft;
        if (b & 0x0008) mask |= kPadDpadRight;
        if (b & 0x1000) mask |= kPadA;
        if (b & 0x2000) mask |= kPadB;
        if (b & 0x4000) mask |= kPadX;
        if (b & 0x8000) mask |= kPadY;
        if (b & 0x0100) mask |= kPadLB;
        if (b & 0x0200) mask |= kPadRB;
        if (b & 0x0040) mask |= kPadLS;
        if (b & 0x0080) mask |= kPadRS;
        if (b & 0x0020) mask |= kPadBack;
        if (st.Gamepad.bLeftTrigger > 90)  mask |= kPadLT;
        if (st.Gamepad.bRightTrigger > 90) mask |= kPadRT;
    }
    return mask;
}

void poll_pad_bridge(double dt)
{
    g_pad.probe_t += dt;
    if (!g_pad.sdl_mod && g_pad.probe_t >= 0.5) {
        g_pad.probe_t = 0.0;
        resolve_sdl3_pad_api();
    }
    bool sdl_has = false;
    bool xi_has = false;
    const uint32_t sdl_mask = read_sdl3_pad(sdl_has);
    const uint32_t xi_mask = read_xinput_pad(xi_has);
    const uint64_t hms = g_pad.hid_last_ms.load(std::memory_order_acquire);
    // v1.0.51: the HID mask is sniffed from another mod's own reads (Menyoo); those can stop at any
    // moment (they did as soon as the wheel opened), which froze the pad state for 5 s: the first wheel
    // ignored L1/R1 and stayed open. A report every 250 ms or the PAD:: fallback takes over at once.
    const bool hid_has = (hms != 0) && (GetTickCount64() - hms < 250u);
    if (hid_has != g_pad.hid_was_live && g_pad.hid_logs < 6) {
        ++g_pad.hid_logs;
        plog(VISE_LOG_INFO, "vi-emotes-pose: pad bridge hid %s", hid_has ? "live" : "stale (PAD:: fallback)");
    }
    g_pad.hid_was_live = hid_has;
    const uint32_t hid_mask = hid_has ? g_pad.hid_mask.load(std::memory_order_acquire) : 0u;
    const bool has = sdl_has || xi_has || hid_has;
    const uint32_t mask = sdl_mask | xi_mask | hid_mask;
    if (has && !g_pad.logged_ready) {
        g_pad.logged_ready = true;
        plog(VISE_LOG_INFO, "vi-emotes-pose: pad bridge ready (sdl3=%d xinput=%d hid=%d)",
             sdl_has ? 1 : 0, xi_has ? 1 : 0, hid_has ? 1 : 0);
    } else if (!has && !g_pad.logged_ready && g_pad.diag_logs < 3) {
        g_pad.diag_t += dt;
        if (g_pad.diag_t >= 5.0) {
            g_pad.diag_t = 0.0;
            ++g_pad.diag_logs;
            plog(VISE_LOG_INFO, "vi-emotes-pose: pad bridge waiting (sdl_mod=%d was_init=0x%X count=%d gp_null=%d owned=%d xi=%d)",
                 g_pad.sdl_mod ? 1 : 0, g_pad.dbg_was_init, g_pad.dbg_count,
                 g_pad.dbg_gp_null ? 1 : 0, g_pad.owned_gp ? 1 : 0, xi_has ? 1 : 0);
        }
    }
    if (!g_pad.synced_once || has != g_pad.last_has || mask != g_pad.last_mask) {
        g_pad.synced_once = true;
        g_pad.last_has = has;
        g_pad.last_mask = mask;
        char buf[96];
        std::snprintf(buf, sizeof(buf), R"({"cmd":"pad","has":"%d","mask":"%u"})", has ? 1 : 0, mask);
        status(buf);
    }
}

void shutdown_pad_bridge()
{
    if (g_pad.owned_gp && g_pad.sdl_close_gp) {
        g_pad.sdl_close_gp(g_pad.owned_gp);
        g_pad.owned_gp = nullptr;
        g_pad.owned_id = 0;
    }
}

void ensure_input_gate_hooks_installed()
{
    if (!g_gate.logged_once)
        install_input_gate_hooks();
}

void poll_input_gate_hooks(double dt)
{
    sync_gate_active_byte();
    static double acc = 0.0;
    static int tries = 0;
    acc += dt;
    // Fast initial warmup (first 10s at 1 Hz) to catch late-loading DLLs (SDL3, Kerosene, Menyoo).
    // Afterwards, run a lightweight self-healing check every 3.0s so Kerosene updates or Workshop
    // plugin hot-reloads that reclaim host IAT entries are re-wrapped automatically with <5 us cost.
    const double interval = (tries < 10) ? 1.0 : 3.0;
    if (acc < interval)
        return;
    acc = 0.0;
    if (tries < 10) {
        ++tries;
        install_input_gate_hooks();
        return;
    }
    bool need_reinstall = false;
    {
        std::lock_guard lk(g_gate.mtx);
        for (const GateIatBypass& b : g_gate.iat_bypasses) {
            if (b.slot && *b.slot != b.stub) {
                need_reinstall = true;
                break;
            }
        }
        if (!need_reinstall && !g_gate.sdl_gp_btn.installed && GetModuleHandleW(L"SDL3.dll"))
            need_reinstall = true;
    }
    if (need_reinstall)
        install_input_gate_hooks();
}

void shutdown_input_gate_hooks()
{
    std::lock_guard lk(g_gate.mtx);
    g_gate.active_byte.store(0u, std::memory_order_release);
    remove_iat_bypasses_locked();
    remove_near_hook_locked(g_gate.x14_get_state);
    remove_near_hook_locked(g_gate.x14_get_state_ex);
    remove_near_hook_locked(g_gate.x14_raw_state);
    remove_near_hook_locked(g_gate.x14_compat_state);
    remove_near_hook_locked(g_gate.x910_get_state);
    remove_near_hook_locked(g_gate.x13_get_state);
    remove_near_hook_locked(g_gate.x13_get_state_ex);
    remove_near_hook_locked(g_gate.vh_get_pad);
    remove_near_hook_locked(g_gate.u32_async_key);
    remove_near_hook_locked(g_gate.u32_key_state);
    remove_slot_hook_locked(g_gate.u32_kbd_state);
    remove_slot_hook_locked(g_gate.u32_raw_input);
    remove_near_hook_locked(g_gate.u32_raw_buf);
    remove_near_hook_locked(g_gate.w32u_async_key);
    remove_near_hook_locked(g_gate.hid_usages);
    remove_near_hook_locked(g_gate.hid_usage_val);
    remove_near_hook_locked(g_gate.hidd_get_attrs);
    remove_near_hook_locked(g_gate.hidd_get_ppd);
    remove_near_hook_locked(g_gate.hidd_input_rep);
    remove_near_hook_locked(g_gate.mm_joy_pos);
    remove_near_hook_locked(g_gate.mm_joy_pos_ex);
    remove_near_hook_locked(g_gate.kb_read_file);
    remove_near_hook_locked(g_gate.kb_get_ov);
    remove_near_hook_locked(g_gate.kb_get_ov_ex);
    remove_near_hook_locked(g_gate.nt_read_file);
    remove_slot_hook_locked(g_gate.sdl_gp_btn);
    remove_slot_hook_locked(g_gate.sdl_gp_axis);
    remove_slot_hook_locked(g_gate.sdl_joy_btn);
    remove_slot_hook_locked(g_gate.sdl_joy_axis);
    remove_slot_hook_locked(g_gate.sdl_joy_hat);
    remove_slot_hook_locked(g_gate.sdl_kbd_state);
}

// The emote wheel is a Luau HUD (vise.ui.on_hud) drawn on VISE's in-process DX12 overlay. With
// vise.ini frame_gen_compat = auto (the default) VISE skips that overlay when a frame generation
// stack is loaded - on VODKA Streamline always is, even with frame generation off - unless a native
// plugin registered a HUD callback by the end of plugin startup (frame_gen_overlay_required: a
// ViceHook .asi, register_hud or register_ui). Luau HUDs are not counted, so without Kerosene the
// wheel opened but was never drawn. One empty HUD callback, registered in vise_plugin_init, keeps the
// overlay on for every install with no vise.ini edit (frame_gen_compat = safe still wins).
vise_handle_t g_overlay_hud{};

void VISE_CALL overlay_keepalive_hud(void*, const vise_draw_api_v1*) {}

bool host_has_hud_api(const vise_host_api_v1* host)
{
    return host && host->size >= offsetof(vise_host_api_v1, unregister_hud) + sizeof(void*) &&
           host->register_hud != nullptr && host->unregister_hud != nullptr;
}

void keep_overlay_on(const vise_host_api_v1* host)
{
    if (!host_has_hud_api(host)) {
        plog(VISE_LOG_WARN, "vi-emotes-pose: this VISE has no register_hud: the emote wheel may not show");
        return;
    }
    const vise_status_t st = host->register_hud(host->ctx, &overlay_keepalive_hud, nullptr, &g_overlay_hud);
    if (st == VISE_OK)
        plog(VISE_LOG_INFO, "vi-emotes-pose: HUD consumer registered (keeps the DX12 overlay on for the emote wheel)");
    else
        plog(VISE_LOG_WARN, "vi-emotes-pose: register_hud failed (%d): the emote wheel may not show (vise.ini enable_overlay?)",
             static_cast<int>(st));
}

} // namespace

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info)
{
    const vise::Host api(host);
    if (const auto st = api.check(); st != VISE_OK)
        return st;
    if (g.host)
        return VISE_ERR_ALREADY_REGISTERED;
    if (const auto st = vise::fill_info(info, "vi-emotes-pose", "1.0.59", "VI Emotes"); st != VISE_OK)
        return st;
    g.host = api;
    g.self_pid = GetCurrentProcessId();
    keep_overlay_on(host);
    if (!api.has_hooks()) {
        api.log(VISE_LOG_INFO, "vi-emotes-pose: this host has no function hooks; nothing to do");
        return VISE_OK;
    }
    vise_target_image_info_v1 img{};
    img.size = sizeof(img);
    if (api.target_image(&img) != VISE_OK || !img.base_address) {
        api.log(VISE_LOG_WARN, "vi-emotes-pose: no game image");
        return VISE_OK;
    }
    g.base = img.base_address;
    if (!check_fn(kHandleToEntity, "handle_to_entity") || !check_fn(kPedSkeleton, "ped_skeleton_of") ||
        !check_fn(kBoneIndex, "bone_index") || !check_fn(kParentOf, "parent_of"))
        return VISE_OK;
    g.handle_to_entity = reinterpret_cast<HandleToEntityFn*>(g.base + kHandleToEntity.rva);
    g.ped_skeleton = reinterpret_cast<PedSkeletonFn*>(g.base + kPedSkeleton.rva);
    g.bone_index = reinterpret_cast<BoneIndexFn*>(g.base + kBoneIndex.rva);
    g.parent_of = reinterpret_cast<ParentOfFn*>(g.base + kParentOf.rva);
    if (check_fn(kEntityToHandle, "entity_to_handle")) {
        g.entity_to_handle = reinterpret_cast<EntityToHandleFn*>(g.base + kEntityToHandle.rva);
        if (check_fn(kGetClosestPedBody, "get_closest_ped") && check_fn(kQueryPedGrid, "query_ped_grid")) {
            g.query_ped_grid = reinterpret_cast<QueryPedGridFn*>(g.base + kQueryPedGrid.rva);
            g.ped_grid_ready = true;
        }
        if (check_fn(kGetNearbyPedsBody, "entity_pools")) {
            g.ped_pool_ready = true;
        }
    }
    if (check_fn(kPauseTimerFn, "pause_timer") && check_fn(kPauseUserFn, "pause_user") &&
        check_fn(kPauseSysFn, "pause_sys")) {
        g.pause_flags_ready = true;
    }
    if (check_fn(kAudioEngineFn, "audio_engine")) {
        g.audio_pause_ready = true;
    }
    if (check_fn(kShopEntryFn, "shop_entry") && check_fn(kShopExitFn, "shop_exit")) {
        g.shop_hash_ready = true;
    }
    if (check_fn(kUiStateFn, "ui_state")) {
        g.ui_state_ready = true;
    }

    // <game>/plugins/vi-emotes-pose.asi -> <game>/scripts/vi_emotes/poses/ (and fortnite/poses/)
    HMODULE self = nullptr;
    wchar_t path[MAX_PATH]{};
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&on_tick), &self);
    GetModuleFileNameW(self, path, MAX_PATH);
    std::wstring dir(path);
    for (int up = 0; up < 2; ++up)
        dir = dir.substr(0, dir.find_last_of(L"\\/"));
    g.scripts_dir = dir + L"\\scripts\\";
    g.poses_dirs = {dir + L"\\scripts\\vi_emotes\\poses\\", dir + L"\\scripts\\vi_emotes\\fortnite\\poses\\"};
    g.ini_path = dir + L"\\plugins\\vi-emotes-pose.ini";
    load_arm_config();
    const bool audio_ok = g_music.available();

    const auto st = api.register_hook(kEvalPoseRva, &on_eval_pose, &g.original, &g.hook, kEvalPoseStart);
    if (st != VISE_OK) {
        plog(VISE_LOG_WARN, "vi-emotes-pose: could not hook the pose pass (status %d)", static_cast<int>(st));
        return VISE_OK;
    }
    bool fast_ok = false;
    bool cloth_ok = false;
    bool expr_ok = false;
    bool shop_ok = false;
    if (api.register_hook(kShopToggleRva, &on_shop_menu_toggled, &g.shop_toggle_original, &g.shop_toggle_hook, kShopToggleStart) == VISE_OK)
        shop_ok = true;
    if (check_fn(kEnqueuePose, "enqueue_pose")) {
        const auto fst = api.register_hook(kFastPoseJobRva, &on_fast_pose_job, &g.fast_pose_original, &g.fast_pose_hook, kFastPoseJobStart);
        fast_ok = (fst == VISE_OK);
        if (!fast_ok)
            plog(VISE_LOG_WARN, "vi-emotes-pose: could not hook the fast pose pass (status %d)", static_cast<int>(fst));
        const auto cst = api.register_hook(kClothJobRva, &on_cloth_job, &g.cloth_original, &g.cloth_hook, kClothJobStart);
        cloth_ok = (cst == VISE_OK);
        if (!cloth_ok)
            plog(VISE_LOG_WARN, "vi-emotes-pose: could not hook the cloth pass (status %d)", static_cast<int>(cst));
        const auto est = api.register_hook(kExprJobRva, &on_expr_job, &g.expr_original, &g.expr_hook, kExprJobStart);
        expr_ok = (est == VISE_OK);
        if (!expr_ok)
            plog(VISE_LOG_WARN, "vi-emotes-pose: could not hook the expressions pass (status %d)", static_cast<int>(est));
    }
    g.wheel_thread = CreateThread(nullptr, 0, &wheel_thread_proc, nullptr, 0, &g.wheel_tid);
    g.preload_stop.store(false, std::memory_order_release);
    g.preload_done_cnt.store(-1, std::memory_order_release);
    g.preload_thread = CreateThread(nullptr, 0, &clip_preloader_proc, nullptr, 0, nullptr);
    install_input_gate_hooks();
    if (g.pause_flags_ready || g.audio_pause_ready) {
        g.pause_stop.store(false, std::memory_order_release);
        g.pause_thread = CreateThread(nullptr, 0, &pause_thread_proc, nullptr, 0, nullptr);
    }
    api.register_tick(&on_tick, nullptr, &g.tick);
    api.subscribe_event("vi_emotes:pose", &on_event, nullptr, &g.sub);
    plog(VISE_LOG_INFO, "vi-emotes-pose: ready (pose pass hooked%s%s%s%s%s%s%s%s%s)",
         fast_ok ? ", fast pose hooked" : "", expr_ok ? ", expr pass hooked" : "",
         cloth_ok ? ", cloth pass hooked" : "", g.ped_grid_ready ? ", ped grid ready" : "",
         g.ped_pool_ready ? ", ped pool ready" : "", g.wheel_thread ? ", mouse wheel ready" : "",
         audio_ok ? ", xaudio2 music ready" : "", g.pause_thread ? ", pause watcher ready" : "",
         (shop_ok || g.shop_hash_ready) ? ", shop ui watcher ready" : "");
    return VISE_OK;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host)
{
    if (g.host.get() != host)
        return;
    if (vise_handle_valid(g_overlay_hud) && host_has_hud_api(host))
        host->unregister_hud(host->ctx, g_overlay_hud);
    g_overlay_hud = vise_handle_t{};
    g.preload_stop.store(true, std::memory_order_release);
    if (g.preload_thread) {
        WaitForSingleObject(g.preload_thread, 1000);
        CloseHandle(g.preload_thread);
        g.preload_thread = nullptr;
    }
    g.pause_stop.store(true, std::memory_order_release);
    if (g.pause_thread) {
        WaitForSingleObject(g.pause_thread, 500);
        CloseHandle(g.pause_thread);
        g.pause_thread = nullptr;
    }
    g.wheel_open.store(false, std::memory_order_release);
    g.wheel_hold.store(false, std::memory_order_release);
    g.wheel_lock_until_ms.store(0, std::memory_order_release);
    shutdown_pad_bridge();
    shutdown_input_gate_hooks();
    if (g.wheel_thread) {
        if (g.wheel_tid)
            PostThreadMessageW(g.wheel_tid, WM_QUIT, 0, 0);
        WaitForSingleObject(g.wheel_thread, 500);
        CloseHandle(g.wheel_thread);
        g.wheel_thread = nullptr;
        g.wheel_tid = 0;
    }
    // the host removed the hook; a pose thread may still be finishing in it, so nothing is freed
    g_music.shutdown();
    for (Slot& sl : g.slots)
        retire_slot(sl);
    g.host.unregister_tick(g.tick);
    g.host.unsubscribe_event(g.sub);
    g.host.log(VISE_LOG_INFO, "vi-emotes-pose: shutdown");
}
