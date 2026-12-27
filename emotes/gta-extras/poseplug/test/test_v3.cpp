// Offline check of pose_core.hpp with a version 3 (RDR2) clip: a GTA-like fake skeleton (4 spine
// bones, Neck_1, 3-joint fingers, T-pose bind, model space turned 30 degrees) in three bone-axis
// conventions. Every posed bone must point where the clip points it.
#include "../src/pose_core.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

using namespace vip;

struct FakeBone {
    std::string name;
    int parent;
    V3 pos;   // world, before the model turn
    V3 dir;   // world direction of the bone (to its child), forward = +y
};

static Q qz(float deg)
{
    const float h = deg * 3.14159265f / 360.0f;
    return {0, 0, std::sin(h), std::cos(h)};
}

static float angle_deg(V3 a, V3 b)
{
    const float c = std::fmax(-1.0f, std::fmin(1.0f, dot(norm(a), norm(b))));
    return std::acos(c) * 57.29578f;
}

static float qangle_deg(Q a, Q b)
{
    const float d = std::fabs(qdot(qnorm(a), qnorm(b)));
    return 2.0f * std::acos(std::fmin(1.0f, d)) * 57.29578f;
}

static std::vector<FakeBone> make_bones()
{
    std::vector<FakeBone> b;
    auto add = [&](const std::string& n, int p, V3 pos, V3 dir) {
        b.push_back({n, p, pos, norm(dir)});
        return static_cast<int>(b.size()) - 1;
    };
    const int root = add("SKEL_ROOT", -1, {0, 0, 1.0f}, {0, 0, 1});
    const int pel = add("SKEL_Pelvis", root, {0, 0, 1.0f}, {0, 0, -1});
    const int sr = add("SKEL_Spine_Root", root, {0, 0, 1.0f}, {0, 0, 1});
    int prev = sr;
    float z = 1.05f;
    for (int i = 0; i < 4; ++i) {
        prev = add("SKEL_Spine" + std::to_string(i), prev, {0, 0, z}, {0, 0, 1});
        z += 0.12f;
    }
    const int sp3 = prev;
    const int neck = add("SKEL_Neck_1", sp3, {0, 0, z}, {0, 0, 1});
    add("SKEL_Head", neck, {0, 0, z + 0.1f}, {0, 0, 1});
    for (int side = 0; side < 2; ++side) {
        const char* s = side == 0 ? "L" : "R";
        const float sx = side == 0 ? -1.0f : 1.0f; // left is -x
        const float sh = z - 0.05f;
        const int cl = add(std::string("SKEL_") + s + "_Clavicle", sp3, {sx * 0.03f, 0, sh}, {sx, 0, 0});
        const int ua = add(std::string("SKEL_") + s + "_UpperArm", cl, {sx * 0.18f, 0, sh}, {sx, 0, 0});
        const int fa = add(std::string("SKEL_") + s + "_Forearm", ua, {sx * 0.46f, 0, sh}, {sx, 0, 0});
        const int ha = add(std::string("SKEL_") + s + "_Hand", fa, {sx * 0.71f, 0, sh}, {sx, 0, 0});
        for (int f = 0; f < 5; ++f) {
            int fp = ha;
            for (int j = 0; j < 3; ++j)
                fp = add(std::string("SKEL_") + s + "_Finger" + std::to_string(f) + std::to_string(j), fp,
                         {sx * (0.79f + 0.04f * j), 0.04f - 0.02f * f, sh}, {sx, 0, 0});
        }
        const int th = add(std::string("SKEL_") + s + "_Thigh", pel, {sx * 0.1f, 0, 0.95f}, {0, 0, -1});
        const int ca = add(std::string("SKEL_") + s + "_Calf", th, {sx * 0.1f, 0, 0.5f}, {0, 0, -1});
        const int fo = add(std::string("SKEL_") + s + "_Foot", ca, {sx * 0.1f, 0, 0.08f}, {0, 0.95f, -0.3f});
        add(std::string("SKEL_") + s + "_Toe0", fo, b[fo].pos + b[fo].dir * 0.135f, {0, 1, 0});
    }
    return b;
}

// convention 0: x along the bone (RDR2's), 1: y along the bone, 2: left side x pointing backwards
static Q bone_world_rot(const FakeBone& fb, int convention)
{
    const V3 x = fb.dir;
    V3 up = std::fabs(x.z) > 0.9f ? V3{0, 1, 0} : V3{0, 0, 1};
    V3 y = norm(up - x * dot(up, x));
    if (std::fabs(x.z) > 0.9f)
        y = norm(V3{0, 1, 0} - x * dot(V3{0, 1, 0}, x));
    const V3 zc = cross(x, y);
    Q r = from_columns(x, y, zc);
    if (convention == 1)
        r = mul(r, qz(-90)); // local +y now points along the bone
    if (convention == 2 && fb.name.find("_L_") != std::string::npos)
        r = mul(r, qz(180)); // left bones point along -x
    return r;
}

static int run(const Clip& clip, int convention, bool game_palm = false)
{
    const std::vector<FakeBone> fb = make_bones();
    const int n = static_cast<int>(fb.size());
    const Q turn = qz(30);
    std::vector<Q> wr(n);
    std::vector<V3> wp(n);
    for (int i = 0; i < n; ++i) {
        wr[i] = qnorm(mul(turn, bone_world_rot(fb[i], convention)));
        wp[i] = rotate(turn, fb[i].pos);
    }
    Skeleton s;
    s.parent.resize(n);
    s.bind_rot.resize(n);
    s.bind_pos.resize(n);
    for (int i = 0; i < n; ++i) {
        const int p = fb[i].parent;
        s.parent[i] = p;
        s.bind_rot[i] = p < 0 ? wr[i] : qnorm(mul(conj(wr[p]), wr[i]));
        s.bind_pos[i] = p < 0 ? wp[i] : rotate(conj(wr[p]), wp[i] - wp[p]);
    }
    s.entry_bone.assign(clip.entries.size(), -1);
    for (size_t e = 0; e < clip.entries.size(); ++e)
        for (int i = 0; i < n; ++i)
            if (joaat(fb[i].name.c_str()) == clip.entries[e].tag ||
                (clip.entries[e].alt_tag && joaat(fb[i].name.c_str()) == clip.entries[e].alt_tag))
                s.entry_bone[e] = i;

    Retarget r;
    r.use_foot_ik = false; // direction checks vs the clip; the foot IK bends legs on purpose
    r.keep_game_palm = game_palm;
    if (!r.prepare(clip, s)) {
        std::printf("FAIL prepare: %s\n", r.note.c_str());
        return 1;
    }
    std::printf("convention %d: mapped %d, write %zu, offset bones %zu, basis (%.3f %.3f %.3f %.3f), axes %d same / %d flipped / %d turned\n",
                convention, r.mapped, r.write.size(), r.offset_bones.size(), r.basis.x, r.basis.y, r.basis.z, r.basis.w,
                r.axes_same, r.axes_flipped, r.axes_turned);
    int bad = 0;
    float worst_dir = 0, worst_rot = 0;
    for (float t : {0.0f, 0.37f, 1.1f, 2.5f, 4.0f}) {
        std::vector<Q> rot;
        std::vector<V3> pos;
        r.evaluate(clip, s, t, rot, pos);
        std::vector<Q> lq = s.bind_rot;
        std::vector<V3> lp = s.bind_pos;
        for (size_t i = 0; i < r.write.size(); ++i)
            lq[r.write[i]] = rot[i];
        for (size_t k = 0; k < r.offset_bones.size(); ++k)
            lp[r.offset_bones[k]] = pos[k];
        std::vector<Q> gq(n);
        std::vector<V3> gp(n);
        for (int i = 0; i < n; ++i) {
            const int p = s.parent[i];
            gq[i] = p < 0 ? lq[i] : qnorm(mul(gq[p], lq[i]));
            gp[i] = p < 0 ? lp[i] : gp[p] + rotate(gq[p], lp[i]);
        }
        V3 off;
        std::vector<Q> w;
        clip.sample(t, off, w);
        for (size_t e = 0; e < clip.entries.size(); ++e) {
            const int b = s.entry_bone[e];
            if (b < 0)
                continue;
            const Q want = qnorm(mul(r.basis, w[e])); // clip bone frame in the game's model space
            // direction: to the first mapped child down the chain
            for (int c = 0; c < n; ++c) {
                if (s.parent[c] != b)
                    continue;
                bool child_mapped = false;
                for (size_t e2 = 0; e2 < clip.entries.size(); ++e2)
                    if (s.entry_bone[e2] == c)
                        child_mapped = true;
                if (!child_mapped)
                    continue;
                // only the chain child the clip names (fingers: the middle finger for the hand)
                const int ce = clip.entries[e].child_entry;
                bool on_chain = false;
                for (int x = ce, guard = 0; x >= 0 && guard < 64; x = clip.entries[x].child_entry, ++guard)
                    if (s.entry_bone[x] == c)
                        on_chain = true;
                if (!on_chain)
                    continue;
                if (game_palm && (r.finger_mode[e] || r.finger_mode[static_cast<size_t>(ce)]))
                    continue;
                V3 expected_direction = rotate(want, V3{1, 0, 0});
                if (clip.entries[e].flags & kBindDelta)
                    expected_direction = rotate(mul(want, conj(r.basis)), wp[c] - wp[b]);
                const float da = angle_deg(gp[c] - gp[b], expected_direction);
                worst_dir = std::fmax(worst_dir, da);
                if (da > 1.0f) {
                    if (++bad < 8)
                        std::printf("  t=%.2f %s -> %s direction off by %.2f deg\n", t, fb[b].name.c_str(), fb[c].name.c_str(), da);
                }
            }
            // v1.0.51 game-palm fingers, for clips without an anatomical frame. The imports (anatomical frame) are checked
            // below for every bone, fingers included, against their own frame
            if (convention == 0 && game_palm && !(clip.flags & kClipAnatomicalFrame)) {
                const uint8_t fm = r.finger_mode[e];
                const int pe = clip.entries[e].parent_entry;
                float ra = 0.0f;
                if (fm == 1)
                    ra = qangle_deg(lq[b], s.bind_rot[b]);                       // game metacarpal kept
                else if (fm == 2)
                    ra = qangle_deg(qnorm(mul(conj(gq[s.parent[b]]), gq[b])),  // clip local on the game parent
                                    qnorm(mul(conj(w[pe]), w[e])));
                else
                    ra = qangle_deg(gq[b], want);                                // everything else: exact clip world
                worst_rot = std::fmax(worst_rot, ra);
                if (ra > 1.0f && ++bad < 8)
                    std::printf("  t=%.2f %s (finger mode %d) off by %.2f deg\n", t, fb[b].name.c_str(), fm, ra);
                continue;
            }
            if (convention == 0 || (clip.flags & kClipAnatomicalFrame)) {
                Q expected = want;
                if (clip.entries[e].flags & kBindDelta) {
                    expected = mul(mul(want, conj(r.basis)), wr[b]);
                } else if (clip.flags & kClipAnatomicalFrame) {
                    int c = -1, p = -1;
                    for (int ce = clip.entries[e].child_entry, guard = 0; ce >= 0 && guard < 64; ce = clip.entries[ce].child_entry, ++guard)
                        if ((c = r.entry_bone(s, ce)) >= 0) break;
                    for (int pe = clip.entries[e].parent_entry, guard = 0; pe >= 0 && guard < 64; pe = clip.entries[pe].parent_entry, ++guard)
                        if ((p = r.entry_bone(s, pe)) >= 0) break;
                    V3 axis = rotate(wr[b], V3{1, 0, 0});
                    if (c >= 0 && len(wp[c] - wp[b]) > 1e-5f) axis = wp[c] - wp[b];
                    else if (p >= 0 && len(wp[b] - wp[p]) > 1e-5f) axis = wp[b] - wp[p];
                    const Q reference = anatomical_frame(axis, rotate(turn, V3{0, 1, 0}), rotate(turn, V3{0, 0, 1}));
                    expected = mul(want, mul(conj(reference), wr[b]));
                }
                const float ra = qangle_deg(gq[b], expected);
                worst_rot = std::fmax(worst_rot, ra);
                if (ra > 1.0f && ++bad < 8)
                    std::printf("  t=%.2f %s rotation off by %.2f deg\n", t, fb[b].name.c_str(), ra);
            }
        }
    }
    std::printf("  worst direction error %.3f deg, worst full-rotation error %.3f deg: %s\n", worst_dir, worst_rot,
                bad ? "FAIL" : "PASS");

    // Grounding & live-facing check: configure SKEL_ROOT as the single position target with a shifted
    // AND 180-deg-rotated live idle pose (like RAGE bind -Y vs live gameplay +Y).
    if (game_palm) {
        std::printf("  game palm: %d finger bones on the game hand\n", r.finger_fixed);
        if (clip.flags & kClipAnatomicalFrame ? r.finger_fixed != 0 : r.finger_fixed < 20) // the imports keep their own fingers
            ++bad;
        return bad ? 1 : 0;
    }
    if (convention == 0 && r.root_bone >= 0) {
        std::vector<Q> live_rot = s.bind_rot;
        std::vector<V3> live_pos = s.bind_pos;
        live_rot[r.root_bone] = qnorm(mul(qz(180), live_rot[r.root_bone]));
        live_pos[r.root_bone].z -= 0.08f; // simulate standing idle 8 cm lower than bind pose
        r.use_foot_ik = true; // the feet as they end up in game (foot IK on)
        r.configure_grounding(clip, s, {r.root_bone}, live_rot, live_pos);
        float min_clear = 1e9f;
        for (uint32_t f = 0; f < clip.frames; ++f) {
            if ((clip.flags & kClipGroundStandingOnly) && clip.data[f * clip.stride() + 2] * r.scale < -0.20f)
                continue;
            std::vector<Q> rot;
            std::vector<V3> pos;
            r.evaluate(clip, s, f / clip.fps, rot, pos);
            std::vector<Q> lq = live_rot;
            std::vector<V3> lp = live_pos;
            for (size_t i = 0; i < r.write.size(); ++i)
                lq[r.write[i]] = rot[i];
            for (size_t k = 0; k < r.pos_bones.size() && k < pos.size(); ++k)
                lp[r.pos_bones[k]] = pos[k];
            std::vector<Q> gq(n);
            std::vector<V3> gp(n);
            for (int i = 0; i < n; ++i) {
                const int p = s.parent[i];
                gq[i] = p < 0 ? lq[i] : qnorm(mul(gq[p], lq[i]));
                gp[i] = p < 0 ? lp[i] : gp[p] + rotate(gq[p], lp[i]);
            }
            const int lf = r.leg_bones[2], lto = r.leg_bones[3], rf = r.leg_bones[6], rto = r.leg_bones[7];
            float c = std::fmin(gp[lf].z - r.ref_ankle_z, gp[rf].z - r.ref_ankle_z);
            if (r.has_toes && lto >= 0 && rto >= 0)
                c = std::fmin(c, std::fmin(gp[lto].z - r.ref_toe_z, gp[rto].z - r.ref_toe_z));
            min_clear = std::fmin(min_clear, c);
        }
        const float basis_err = qangle_deg(r.basis, mul(qz(210), conj(clip.body)));
        // Riders and airborne clips may keep both feet above the floor for their entire
        // animation. Grounding must prevent penetration, not force an artificial contact.
        const bool g_ok = r.used_live_idle && r.used_live_basis && min_clear >= -0.005f && basis_err < 1.0f;
        std::printf("  grounding+facing (root=%d, live=%d, lbasis=%d, scale=%.2f, bias=%+.3fm): min foot %+.4fm, basis err %.2f deg: %s\n",
                    r.root_bone, r.used_live_idle ? 1 : 0, r.used_live_basis ? 1 : 0, r.scale, r.ground_bias, min_clear,
                    basis_err, g_ok ? "PASS" : "FAIL");
        if (!g_ok)
            ++bad;

        r.use_foot_ik = false; // rotation checks below compare with the clip itself
        // Regression test: tilted live SKEL_ROOT (40 deg) + missing parent track (Spine_Root / Clavicle)
        // must still land writable children at the exact upright world orientation.
        {
            const Q tilt{std::sin(20.0f * 3.14159265f / 180.0f), 0.0f, 0.0f, std::cos(20.0f * 3.14159265f / 180.0f)};
            const Q tilted_root = qnorm(mul(tilt, live_rot[0]));
            std::vector<uint8_t> writable(r.write.size(), 1u);
            std::vector<Q> fb_lrot(r.write.size());
            for (size_t i = 0; i < r.write.size(); ++i) {
                const int b = r.write[i];
                fb_lrot[i] = s.bind_rot[b];
                if (fb[b].name == "SKEL_Spine_Root" || fb[b].name == "SKEL_L_Clavicle")
                    writable[i] = 0u;
            }
            std::vector<Q> rot_t;
            std::vector<V3> pos_t;
            r.evaluate(clip, s, 0.5f, rot_t, pos_t, &tilted_root, writable.data(), fb_lrot.data());
            std::vector<Q> lq = s.bind_rot;
            lq[0] = tilted_root;
            for (size_t i = 0; i < r.write.size(); ++i)
                if (writable[i])
                    lq[r.write[i]] = rot_t[i];
            std::vector<Q> gq(n);
            for (int i = 0; i < n; ++i) {
                const int p = s.parent[i];
                gq[i] = p < 0 ? lq[i] : qnorm(mul(gq[p], lq[i]));
            }
            V3 off;
            std::vector<Q> cw;
            clip.sample(0.5f, off, cw);
            float max_child_err = 0.0f;
            for (size_t i = 0; i < r.write.size(); ++i) {
                if (!writable[i])
                    continue;
                const int b = r.write[i];
                const int e = r.bone_entry[b];
                if (e < 0)
                    continue;
                const Q want = qnorm(mul(mul(mul(r.basis, cw[e]), conj(r.basis)), r.target[e]));
                max_child_err = std::fmax(max_child_err, qangle_deg(gq[b], want));
            }
            // Also verify elevated/floating frame (+0.33m) is rejected by configure_grounding
            std::vector<V3> float_lpos = live_pos;
            float_lpos[0].z += 0.33f;
            Retarget rf;
            rf.keep_game_palm = false;
            rf.prepare(clip, s);
            rf.configure_grounding(clip, s, {0}, live_rot, float_lpos, true);
            const bool npc_ok = max_child_err < 0.25f && !rf.used_live_idle && std::fabs(rf.ground_bias) < 0.16f;
            std::printf("  npc tilt+missing-track+float guard: child err %.3f deg, float_live=%d, float_bias=%+.3fm: %s\n",
                        max_child_err, rf.used_live_idle ? 1 : 0, rf.ground_bias, npc_ok ? "PASS" : "FAIL");
            if (!npc_ok)
                ++bad;
        }

        // 2-bone analytic arm IK test (group emote height-aware hand contact):
        // Verify exact 3D wrist displacement, zero bone stretching (L1/L2 invariant), and preserved Hand orientation.
        {
            std::vector<Q> rot0, rot1;
            std::vector<V3> pos0, pos1;
            r.evaluate(clip, s, 0.5f, rot0, pos0);
            HandIKTarget ik[2]{};
            ik[1].delta_body = {-0.04f, 0.02f, -0.08f}; // R arm: 4 cm inward, 2 cm fwd, 8 cm down
            ik[1].weight = 1.0f;
            r.evaluate(clip, s, 0.5f, rot1, pos1, nullptr, nullptr, nullptr, ik);
            auto fk = [&](const std::vector<Q>& r_in, const std::vector<V3>& p_in, std::vector<Q>& gq, std::vector<V3>& gp) {
                std::vector<Q> lq = live_rot;
                std::vector<V3> lp = live_pos;
                for (size_t i = 0; i < r.write.size(); ++i)
                    lq[r.write[i]] = r_in[i];
                for (size_t k = 0; k < r.pos_bones.size() && k < p_in.size(); ++k)
                    lp[r.pos_bones[k]] = p_in[k];
                gq.resize(n);
                gp.resize(n);
                for (int i = 0; i < n; ++i) {
                    const int p = s.parent[i];
                    gq[i] = p < 0 ? lq[i] : qnorm(mul(gq[p], lq[i]));
                    gp[i] = p < 0 ? lp[i] : gp[p] + rotate(gq[p], lp[i]);
                }
            };
            std::vector<Q> gq0, gq1;
            std::vector<V3> gp0, gp1;
            fk(rot0, pos0, gq0, gp0);
            fk(rot1, pos1, gq1, gp1);
            const int bu = r.arm_bones[1][0], bf = r.arm_bones[1][1], bh = r.arm_bones[1][2];
            const V3 raw_d = rotate(qnorm(mul(r.basis, clip.body)), ik[1].delta_body);
            const float l1_ref = len(gp0[bf] - gp0[bu]);
            const float l2_ref = len(gp0[bh] - gp0[bf]);
            V3 want_rel = (gp0[bh] - gp0[bu]) + raw_d;
            const float wr_len = len(want_rel);
            const float d_min = std::fabs(l1_ref - l2_ref) + 0.025f;
            const float d_max = (l1_ref + l2_ref) * 0.992f;
            if (wr_len > d_max)
                want_rel = want_rel * (d_max / wr_len);
            else if (wr_len < d_min)
                want_rel = want_rel * (d_min / wr_len);
            const V3 got_rel = gp1[bh] - gp1[bu];
            const float pos_err = len(got_rel - want_rel);
            const float l1_err = std::fabs(len(gp1[bf] - gp1[bu]) - l1_ref);
            const float l2_err = std::fabs(len(gp1[bh] - gp1[bf]) - l2_ref);
            const float hand_rot_err = qangle_deg(gq1[bh], gq0[bh]);
            const bool ik_ok = pos_err < 0.002f && l1_err < 1e-4f && l2_err < 1e-4f && hand_rot_err < 0.1f;
            std::printf("  hand_ik (R): pos_err=%.4fm, stretch=%.5fm/%.5fm, hand_rot=%.3f deg: %s\n",
                        pos_err, l1_err, l2_err, hand_rot_err, ik_ok ? "PASS" : "FAIL");
            if (!ik_ok)
                ++bad;

            // Predictive FK probe test: probe_bone_pos (hand + shoulder + wrist + reach) must match full FK to < 0.2 mm
            V3 probed{}, probed_sh{}, probed_wr{};
            float rmin = 0.0f, rmax = 0.0f;
            const bool r_ok = r.probe_arm_reach(s, 1, rmin, rmax);
            const bool p_ok = r.probe_bone_pos(clip, s, bh, 0.5f, probed, 1, &probed_sh, &probed_wr);
            const Q inv_bm = conj(qnorm(mul(r.basis, clip.body)));
            const V3 expect_body = rotate(inv_bm, gp0[bh]);
            const V3 expect_sh = rotate(inv_bm, gp0[bu]);
            const float probe_err = len(probed - expect_body);
            const float sh_err = len(probed_sh - expect_sh);
            const float wr_err = len(probed_wr - expect_body);
            const bool reach_ok = r_ok && std::fabs(rmax - (l1_ref + l2_ref) * 0.992f) < 1e-4f && rmin > 0.0f;
            const bool probe_pass = p_ok && reach_ok && probe_err < 0.0002f && sh_err < 0.0002f && wr_err < 0.0002f;
            std::printf("  probe_bone_pos (R_Hand+sh+wr+reach): err=%.5fm, sh=%.5fm, wr=%.5fm, rmax=%.3fm: %s\n",
                        probe_err, sh_err, wr_err, rmax, probe_pass ? "PASS" : "FAIL");
            if (!probe_pass)
                ++bad;
        }
    }
    return bad ? 1 : 0;
}

int main(int argc, char** argv)
{
    if (argc < 2) {
        std::puts("usage: test_v3 <clip.vian>");
        return 2;
    }
    Clip clip;
    std::string err;
    std::wstring wpath(argv[1], argv[1] + std::strlen(argv[1]));
    if (!clip.load(wpath.c_str(), err)) {
        std::printf("FAIL load: %s\n", err.c_str());
        return 1;
    }
    std::printf("clip: version %u, %u frames, intro %u, %zu entries, flags %u\n", clip.version, clip.frames, clip.loop_start,
                clip.entries.size(), clip.flags);
    // the intro plays once, then the loop part repeats
    uint32_t f0, f1;
    float a;
    clip.frame_at(clip.duration() + 0.5f / clip.fps, f0, f1, a);
    const bool wrap_ok = f0 >= clip.loop_start;
    std::printf("after one pass: frame %u (loop starts at %u): %s\n", f0, clip.loop_start, wrap_ok ? "PASS" : "FAIL");
    int fails = wrap_ok ? 0 : 1;
    if (clip.loop && clip.frames > clip.loop_start + 8u) {
        V3 o0, o1;
        std::vector<Q> q0, q1;
        clip.sample(clip.duration() - 1e-4f, o0, q0);
        clip.sample(clip.duration(), o1, q1);
        float max_deg = 0.0f;
        for (size_t i = 0; i < q0.size(); ++i)
            max_deg = std::fmax(max_deg, qangle_deg(q0[i], q1[i]));
        const float off_err = len(o1 - o0);
        const bool seam_ok = max_deg < 0.5f && off_err < 0.005f;
        std::printf("loop seam continuity (blend %.1ff): rot gap %.3f deg, off gap %.4fm: %s\n",
                    clip.loop_blend, max_deg, off_err, seam_ok ? "PASS" : "FAIL");
        if (!seam_ok)
            ++fails;
    }
    for (int c = 0; c < 3; ++c)
        fails += run(clip, c);
    std::printf("fingers on the game palm (v1.0.51):\n");
    fails += run(clip, 0, true);
    std::printf(fails ? "FAILED\n" : "ALL PASS\n");
    return fails ? 1 : 0;
}
