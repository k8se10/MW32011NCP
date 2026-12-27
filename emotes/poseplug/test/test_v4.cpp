// Offline check of pose_core.hpp with a version 4 (Fortnite rest-delta) clip on a GTA-like fake
// skeleton (T-pose bind, 4-bone fingers with metacarpals, model space turned 30 degrees) in three
// bone-axis conventions:
//   - every turned bone points where the clip's delta turns the source rest direction,
//   - hands keep the source palm plane, untouched bones get the delta on their own bind,
//   - with an old version 3 clip of the same emote: limb directions are compared (same dance).
// usage: test_v4 <clip v4.vian> [old v3.vian]
#include "../src/pose_core.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace vip;

struct FakeBone {
    std::string name;
    int parent;
    V3 pos;
    V3 dir;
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
    float z = 1.03f;
    for (int i = 0; i < 7; ++i) {
        prev = add("SKEL_Spine" + std::to_string(i), prev, {0, 0, z}, {0, 0.05f, 1});
        z += 0.07f;
    }
    const int sp6 = prev;
    const int n0 = add("SKEL_Neck0", sp6, {0, 0, z}, {0, 0.1f, 1});
    const int n2 = add("SKEL_Neck2", n0, {0, 0.01f, z + 0.06f}, {0, 0.1f, 1});
    add("SKEL_Head", n2, {0, 0.02f, z + 0.12f}, {0, 0, 1});
    for (int side = 0; side < 2; ++side) {
        const char* s = side == 0 ? "L" : "R";
        const float sx = side == 0 ? -1.0f : 1.0f;
        const float sh = z - 0.05f;
        auto nm = [&](const char* x) { return std::string("SKEL_") + s + "_" + x; };
        const int cl = add(nm("Clavicle"), sp6, {sx * 0.03f, 0, sh}, {sx, 0, 0});
        const int ua = add(nm("UpperArm"), cl, {sx * 0.18f, 0, sh}, {sx, 0, 0});
        const int fa = add(nm("Forearm"), ua, {sx * 0.46f, 0, sh}, {sx, 0, 0});
        const int ha = add(nm("Hand"), fa, {sx * 0.71f, 0, sh}, {sx, 0, 0});
        // palm down: fingers spread along -y (index front), thumb forward and down
        int tp = ha;
        for (int j = 0; j < 3; ++j)
            tp = add(nm(("Finger0" + std::to_string(j)).c_str()), tp, {sx * (0.73f + 0.03f * j), 0.03f + 0.015f * j, sh - 0.01f},
                     {sx, 0.4f, -0.2f});
        for (int f = 1; f < 5; ++f) {
            const float y = 0.035f - 0.022f * f;
            int fp = add(nm(("Finger" + std::to_string(f) + "0").c_str()), ha, {sx * 0.72f, y * 0.6f, sh}, {sx, y * 0.5f, 0});
            for (int j = 1; j < 4; ++j)
                fp = add(nm(("Finger" + std::to_string(f) + std::to_string(j)).c_str()), fp,
                         {sx * (0.80f + 0.035f * (j - 1)), y, sh}, {sx, 0, 0});
        }
        const int th = add(nm("Thigh"), pel, {sx * 0.1f, 0, 0.95f}, {0, 0, -1});
        const int ca = add(nm("Calf"), th, {sx * 0.1f, 0, 0.5f}, {0, 0, -1});
        const int fo = add(nm("Foot"), ca, {sx * 0.1f, 0, 0.08f}, {0, 0.95f, -0.3f});
        add(nm("Toe0"), fo, b[fo].pos + b[fo].dir * 0.135f, {0, 1, 0});
    }
    return b;
}

static Q bone_world_rot(const FakeBone& fb, int convention)
{
    const V3 x = fb.dir;
    V3 up = std::fabs(x.z) > 0.9f ? V3{0, 1, 0} : V3{0, 0, 1};
    const V3 y = norm(up - x * dot(up, x));
    const V3 zc = cross(x, y);
    Q r = from_columns(x, y, zc);
    if (convention == 1)
        r = mul(r, qz(-90));
    if (convention == 2 && fb.name.find("_L_") != std::string::npos)
        r = mul(r, qz(180));
    return r;
}

struct Rig {
    std::vector<FakeBone> fb;
    Skeleton s;
    int n = 0;
};

static Rig make_rig(const Clip& clip, int convention)
{
    Rig g;
    g.fb = make_bones();
    g.n = static_cast<int>(g.fb.size());
    const Q turn = qz(30);
    std::vector<Q> wr(g.n);
    std::vector<V3> wp(g.n);
    for (int i = 0; i < g.n; ++i) {
        wr[i] = qnorm(mul(turn, bone_world_rot(g.fb[i], convention)));
        wp[i] = rotate(turn, g.fb[i].pos);
    }
    g.s.parent.resize(g.n);
    g.s.bind_rot.resize(g.n);
    g.s.bind_pos.resize(g.n);
    for (int i = 0; i < g.n; ++i) {
        const int p = g.fb[i].parent;
        g.s.parent[i] = p;
        g.s.bind_rot[i] = p < 0 ? wr[i] : qnorm(mul(conj(wr[p]), wr[i]));
        g.s.bind_pos[i] = p < 0 ? wp[i] : rotate(conj(wr[p]), wp[i] - wp[p]);
    }
    g.s.entry_bone.assign(clip.entries.size(), -1);
    for (size_t e = 0; e < clip.entries.size(); ++e)
        for (int i = 0; i < g.n; ++i)
            if (joaat(g.fb[i].name.c_str()) == clip.entries[e].tag ||
                (clip.entries[e].alt_tag && joaat(g.fb[i].name.c_str()) == clip.entries[e].alt_tag))
                g.s.entry_bone[e] = i;
    return g;
}

static void pose(const Rig& g, const Retarget& r, const std::vector<Q>& rot, const std::vector<V3>& pos, std::vector<Q>& gq,
                 std::vector<V3>& gp)
{
    std::vector<Q> lq = g.s.bind_rot;
    std::vector<V3> lp = g.s.bind_pos;
    for (size_t i = 0; i < r.write.size(); ++i)
        lq[r.write[i]] = rot[i];
    for (size_t k = 0; k < r.offset_bones.size() && k < pos.size(); ++k)
        lp[r.offset_bones[k]] = pos[k];
    gq.resize(g.n);
    gp.resize(g.n);
    for (int i = 0; i < g.n; ++i) {
        const int p = g.s.parent[i];
        gq[i] = p < 0 ? lq[i] : qnorm(mul(gq[p], lq[i]));
        gp[i] = p < 0 ? lp[i] : gp[p] + rotate(gq[p], lp[i]);
    }
}

static int bone(const Rig& g, const char* name)
{
    for (int i = 0; i < g.n; ++i)
        if (g.fb[i].name == name)
            return i;
    return -1;
}

static V3 palm_of(const Rig& g, const std::vector<V3>& gp, const char* s)
{
    auto P = [&](const char* x) { return gp[bone(g, (std::string("SKEL_") + s + "_" + x).c_str())]; };
    return norm(cross(P("Finger11") - P("Finger41"), P("Finger21") - P("Hand")));
}

static int check_v4(const Clip& clip, int convention)
{
    const Rig g = make_rig(clip, convention);
    Retarget r;
    r.use_foot_ik = false; // the direction checks compare against Fortnite's own limb directions; the IK bends legs
    if (!r.prepare(clip, g.s)) {
        std::printf("FAIL prepare: %s\n", r.note.c_str());
        return 1;
    }
    std::printf("convention %d: mapped %d, write %zu, turned %d, palm %d, basis (%.3f %.3f %.3f %.3f)\n", convention, r.mapped,
                r.write.size(), r.rest_turned, r.rest_palm, r.basis.x, r.basis.y, r.basis.z, r.basis.w);
    int bad = 0;
    float worst_dir = 0, worst_rot = 0, worst_palm = 0;
    const float dur = clip.duration();
    for (int k = 0; k < 9; ++k) {
        const float t = dur * k / 8.0f;
        std::vector<Q> rot;
        std::vector<V3> pos;
        r.evaluate(clip, g.s, t, rot, pos);
        std::vector<Q> gq;
        std::vector<V3> gp;
        pose(g, r, rot, pos, gq, gp);
        V3 off;
        std::vector<Q> d;
        clip.sample(t, off, d);
        for (size_t e = 0; e < clip.entries.size(); ++e) {
            const Entry& en = clip.entries[e];
            const int b = g.s.entry_bone[e];
            if (b < 0)
                continue;
            const Q dm = qnorm(mul(mul(r.basis, d[e]), conj(r.basis)));
            const uint32_t mode = en.flags & kModeMask;
            if (mode == kAlignAxis && en.child_entry >= 0 && g.s.entry_bone[en.child_entry] >= 0) {
                const int c = g.s.entry_bone[en.child_entry];
                const V3 want = rotate(dm, rotate(r.basis, en.dir));
                // the bone's own bind vector to the child (the child may sit under another posed bone)
                const V3 lv = rotate(conj(r.bind_world_rot[b]), r.bind_world_pos[c] - r.bind_world_pos[b]);
                const float da = angle_deg(rotate(gq[b], lv), want);
                worst_dir = std::fmax(worst_dir, da);
                if (da > 1.0f && ++bad < 8)
                    std::printf("  t=%.2f %s -> %s off by %.2f deg\n", t, g.fb[b].name.c_str(), g.fb[c].name.c_str(), da);
                if (g.fb[b].name.find("_Hand") != std::string::npos && len(en.palm) > 0.5f) {
                    const char* s = g.fb[b].name.find("_L_") != std::string::npos ? "L" : "R";
                    const V3 ax = norm(want);
                    // the bind palm carried by the hand bone alone
                    std::vector<V3> bp(g.n);
                    for (int i = 0; i < g.n; ++i)
                        bp[i] = rotate(qnorm(mul(gq[b], conj(r.bind_world_rot[b]))), r.bind_world_pos[i] - r.bind_world_pos[b]);
                    V3 a = palm_of(g, bp, s), w = rotate(dm, rotate(r.basis, en.palm));
                    a = a - ax * dot(a, ax);
                    w = w - ax * dot(w, ax);
                    const float pa = angle_deg(a, w);
                    worst_palm = std::fmax(worst_palm, pa);
                    if (pa > 1.0f && ++bad < 8)
                        std::printf("  t=%.2f %s palm plane off by %.2f deg\n", t, g.fb[b].name.c_str(), pa);
                }
            } else if (mode == 0) {
                const float ra = qangle_deg(gq[b], qnorm(mul(dm, r.bind_world_rot[b])));
                worst_rot = std::fmax(worst_rot, ra);
                if (ra > 1.0f && ++bad < 8)
                    std::printf("  t=%.2f %s (no turn) off by %.2f deg\n", t, g.fb[b].name.c_str(), ra);
            }
        }
    }
    std::printf("  worst: direction %.3f deg, palm %.3f deg, untouched %.3f deg: %s\n", worst_dir, worst_palm, worst_rot,
                bad ? "FAIL" : "PASS");
    // In the game the ped stands turned 180 deg from its skeleton's bind pose: the live facing must turn
    // the whole pose (1.0.52 turned only the limbs with the v3 formula and the emotes exploded).
    if (convention == 0) {
        const int root = 0;
        std::vector<Q> live_rot = g.s.bind_rot;
        std::vector<V3> live_pos = g.s.bind_pos;
        const Q up180{r.up_axis.x, r.up_axis.y, r.up_axis.z, 0.0f};
        live_rot[root] = qnorm(mul(up180, live_rot[root]));
        Retarget rl = r;
        rl.configure_grounding(clip, g.s, {root}, live_rot, live_pos);
        if (rl.has_ground_ref) {
            float mn = 1e9f, mx = -1e9f;
            for (float v : rl.bias_curve) {
                mn = std::fmin(mn, v);
                mx = std::fmax(mx, v);
            }
            std::printf("  ground: clip bias %+.3f m, per-frame %+.3f..%+.3f m (%zu frames)\n", rl.ground_bias,
                        rl.bias_curve.empty() ? rl.ground_bias : mn, rl.bias_curve.empty() ? rl.ground_bias : mx,
                        rl.bias_curve.size());
            if (const char* dp = std::getenv("VI_BIAS_DUMP")) {
                if (FILE* df = std::fopen(dp, "w")) {
                    for (size_t f = 0; f < rl.bias_curve.size(); ++f)
                        std::fprintf(df, "%zu,%.4f,%.4f\n", f, f < rl.bias_fc.size() ? rl.bias_fc[f] : 0.0f, rl.bias_curve[f]);
                    std::fclose(df);
                }
            }
            // per-frame feet / pelvis over two passes of the clip, with and without the foot IK
            if (const char* fp = std::getenv("VI_FEET_DUMP")) {
                if (FILE* ff = std::fopen(fp, "w")) {
                    const int pel = bone(g, "SKEL_Pelvis");
                    const int fb[4] = {bone(g, "SKEL_L_Foot"), bone(g, "SKEL_L_Toe0"), bone(g, "SKEL_R_Foot"), bone(g, "SKEL_R_Toe0")};
                    const uint32_t nf = clip.frames * 2;
                    for (uint32_t f = 0; f < nf; ++f) {
                        const float t = static_cast<float>(f) / clip.fps;
                        std::fprintf(ff, "%u", f);
                        for (int ik = 0; ik < 2; ++ik) {
                            Retarget rr = rl;
                            rr.use_foot_ik = ik == 1;
                            std::vector<Q> rot, gq;
                            std::vector<V3> pos, gp;
                            rr.evaluate(clip, g.s, t, rot, pos);
                            rr.offset_bones = rr.pos_bones; // pose() writes pos[] to offset_bones; here they are pos_bones
                            pose(g, rr, rot, pos, gq, gp);
                            auto cl = [&](int a2, int b2) {
                                float c = dot(gp[a2], rr.up_axis) - rr.ref_ankle_z;
                                if (b2 >= 0 && rr.has_toes)
                                    c = std::fmin(c, dot(gp[b2], rr.up_axis) - rr.ref_toe_z);
                                return c;
                            };
                            std::fprintf(ff, ",%.4f,%.4f,%.4f,%.4f,%.4f", dot(gp[pel], rr.up_axis), cl(fb[0], fb[1]),
                                         cl(fb[2], fb[3]), rr.foot_ik_lift[0], rr.foot_ik_lift[1]);
                        }
                        std::fprintf(ff, "\n");
                    }
                    std::fclose(ff);
                }
            }
        }
        const Q turn = qnorm(mul(rl.basis, conj(r.bind_basis)));
        float worst = 0, worst_up = 0;
        for (int k = 0; k < 5; ++k) {
            const float t = clip.duration() * k / 5.0f;
            std::vector<Q> rot0, rot1;
            std::vector<V3> pos0, pos1;
            r.evaluate(clip, g.s, t, rot0, pos0);
            rl.evaluate(clip, g.s, t, rot1, pos1);
            // the plugin's own world rotations (model space) of every written bone
            for (int b : r.write)
                worst = std::fmax(worst, qangle_deg(rl.world[b], qnorm(mul(turn, r.world[b]))));
            // and the body: pelvis -> head through the written chain
            V3 h0{}, h1{};
            for (int x = bone(g, "SKEL_Head"); x > 0 && g.s.parent[x] > 0; x = g.s.parent[x]) {
                h0 = rotate(r.world[g.s.parent[x]], g.s.bind_pos[x] + h0 * 0.0f) + h0;
                h1 = rotate(rl.world[g.s.parent[x]], g.s.bind_pos[x]) + h1;
            }
            worst_up = std::fmax(worst_up, angle_deg(rotate(turn, h0), h1));
        }
        const float turned = qangle_deg(turn, Q{});
        const bool ok = rl.used_live_basis && turned > 179.0f && worst < 1.0f && worst_up < 1.0f;
        std::printf("  live facing 180 deg: basis turned %.1f deg, worst bone %.3f deg, body %.3f deg: %s\n", turned, worst,
                    worst_up, ok ? "PASS" : "FAIL");
        if (!ok)
            ++bad;
    }
    return bad ? 1 : 0;
}

// limb directions of the old (v3) and the new (v4) clip on the same rig
static void compare(const Clip& c4, const Clip& c3)
{
    const Rig g4 = make_rig(c4, 0), g3 = make_rig(c3, 0);
    Retarget r4, r3;
    r3.keep_game_palm = true;
    if (!r4.prepare(c4, g4.s) || !r3.prepare(c3, g3.s)) {
        std::printf("compare: prepare failed\n");
        return;
    }
    const char* names[][2] = {{"L_UpperArm", "L_Forearm"}, {"L_Forearm", "L_Hand"}, {"R_UpperArm", "R_Forearm"},
                              {"R_Forearm", "R_Hand"},     {"L_Thigh", "L_Calf"},   {"L_Calf", "L_Foot"},
                              {"R_Thigh", "R_Calf"},       {"R_Calf", "R_Foot"},    {"L_Hand", "L_Finger21"},
                              {"R_Hand", "R_Finger21"},    {"Spine0", "Spine6"},    {"Spine6", "Head"}};
    const float dur = std::fmin(c4.duration(), c3.duration());
    std::printf("old v3 vs new v4 (%u vs %u frames), limb direction difference in degrees (median / p90):\n", c3.frames, c4.frames);
    std::vector<std::vector<float>> diff(std::size(names));
    for (int k = 0; k < 60; ++k) {
        const float t = dur * k / 60.0f;
        std::vector<Q> rot4, rot3, gq4, gq3;
        std::vector<V3> pos4, pos3, gp4, gp3;
        r4.evaluate(c4, g4.s, t, rot4, pos4);
        r3.evaluate(c3, g3.s, t, rot3, pos3);
        pose(g4, r4, rot4, pos4, gq4, gp4);
        pose(g3, r3, rot3, pos3, gq3, gp3);
        for (size_t i = 0; i < std::size(names); ++i) {
            const int a = bone(g4, ("SKEL_" + std::string(names[i][0])).c_str());
            const int b = bone(g4, ("SKEL_" + std::string(names[i][1])).c_str());
            if (a < 0 || b < 0)
                continue;
            const V3 v4 = gp4[b] - gp4[a];
            const V3 v3 = gp3[b] - gp3[a];
            diff[i].push_back(angle_deg(v4, v3));
        }
    }
    // the same, against the old clip shifted in time and turned about the up axis (spinning dances)
    if (std::getenv("V4_SHIFT")) {
        float best = 1e9f, bt = 0, by = 0;
        for (int sh = -15; sh <= 15; ++sh)
            for (int yd = -180; yd < 180; yd += 5) {
                float sum = 0;
                int cnt = 0;
                for (int k = 0; k < 30; ++k) {
                    const float t = 0.2f + (dur - 1.0f) * k / 30.0f, t3 = t + sh / 30.0f;
                    if (t3 < 0 || t3 > dur) continue;
                    std::vector<Q> rot4, rot3, gq4, gq3;
                    std::vector<V3> pos4, pos3, gp4, gp3;
                    r4.evaluate(c4, g4.s, t, rot4, pos4);
                    r3.evaluate(c3, g3.s, t3, rot3, pos3);
                    pose(g4, r4, rot4, pos4, gq4, gp4);
                    pose(g3, r3, rot3, pos3, gq3, gp3);
                    const V3 up = rotate(r4.basis, rotate(c4.body, V3{0, 0, 1}));
                    const float h = yd * 3.14159265f / 360.0f;
                    const Q yq{up.x * std::sin(h), up.y * std::sin(h), up.z * std::sin(h), std::cos(h)};
                    for (size_t i = 0; i < 8; ++i) {
                        const int a = bone(g4, ("SKEL_" + std::string(names[i][0])).c_str());
                        const int b = bone(g4, ("SKEL_" + std::string(names[i][1])).c_str());
                        sum += angle_deg(rotate(yq, gp4[b] - gp4[a]), gp3[b] - gp3[a]);
                        ++cnt;
                    }
                }
                if (cnt && sum / cnt < best) { best = sum / cnt; bt = static_cast<float>(sh); by = static_cast<float>(yd); }
            }
        std::printf("  best match: shift %+.0f frames, yaw %+.0f deg, mean limb diff %.1f deg\n", bt, by, best);
    }
    for (size_t i = 0; i < std::size(names); ++i) {
        auto& v = diff[i];
        if (v.empty())
            continue;
        std::sort(v.begin(), v.end());
        std::printf("  %-11s -> %-11s %6.1f / %6.1f\n", names[i][0], names[i][1], v[v.size() / 2], v[v.size() * 9 / 10]);
    }
}

int main(int argc, char** argv)
{
    if (argc < 2) {
        std::printf("usage: test_v4 <clip v4.vian> [old v3.vian]\n");
        return 2;
    }
    auto load = [](const char* p, Clip& c) {
        std::wstring w(p, p + std::strlen(p));
        std::string err;
        if (!c.load(w.c_str(), err)) {
            std::printf("FAIL load %s: %s\n", p, err.c_str());
            return false;
        }
        return true;
    };
    Clip c4;
    if (!load(argv[1], c4))
        return 1;
    if (c4.version != 4) {
        std::printf("FAIL: version %u, want 4\n", c4.version);
        return 1;
    }
    std::printf("%s: %u frames, %zu entries, loop_start %u\n", argv[1], c4.frames, c4.entries.size(), c4.loop_start);
    int bad = 0;
    for (int conv = 0; conv < 3; ++conv)
        bad += check_v4(c4, conv);
    if (argc > 2) {
        Clip c3;
        if (load(argv[2], c3))
            compare(c4, c3);
    }
    std::printf(bad ? "FAIL\n" : "ALL PASS\n");
    return bad ? 1 : 0;
}
