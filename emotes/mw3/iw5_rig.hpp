// Puts a VI Emotes clip on a Modern Warfare 3 (IW5) character skeleton.
//
// The clips store one model-space rotation per bone of a RAGE skeleton, whose bones all point along their own +X and
// bend about fixed local axes. MW3's bones point along +X on the left and -X on the right and are rolled differently,
// so each mapped bone gets one constant correction: both skeletons' bones are described by the same anatomical frame
// (the direction to the next joint, plus the axis the joint bends about or the body's right/left/up), and the
// correction turns one description into the other. MW3's half is measured from the model's own bind pose, so any
// character model with the standard bone names works. No game dependency: the offline test shares this file.
//
// Newer clips (kClipAnatomical) come free of any skeleton's bone axes: limb rotations are a frame made of the direction to
// the next joint and the body's forward, torso rotations are changes from standing upright. One constant turn per bone
// takes them to the axes of the standard clips, and from there both kinds share the same fit. The turns were measured on
// dances that exist in both kinds.
#pragma once
#include "vian_clip.hpp"

namespace vip {

constexpr float kInches = 39.3700787f; // game units per metre
// Clip space (x right, y forward, z up) to MW3 model space (x forward, y left, z up).
inline Q ModelBasis() { return from_columns({0, -1, 0}, {1, 0, 0}, {0, 0, 1}); }

inline Q FrameOf(V3 x, V3 z)
{
    x = norm(x);
    z = norm(z - x * dot(z, x));
    return from_columns(x, cross(z, x), z);
}
inline Q AxisAngle(V3 u, float a)
{
    const float s = std::sin(a * 0.5f);
    return {u.x * s, u.y * s, u.z * s, std::cos(a * 0.5f)};
}

struct RigBone {
    std::string name;
    int parent = -1; // index of an earlier bone, or -1
    Q rot;           // bind pose, relative to the parent (model space for a root)
    V3 pos;          // game units
};

struct Pose {
    std::vector<Q> rot; // model space, per bone
    std::vector<V3> pos;
};

class Rig {
public:
    // Bones parents-first. A bone whose name already appeared (a head model repeats the body's spine and neck) is an
    // alias: it gets the first one's transform.
    bool Build(std::vector<RigBone> bones)
    {
        bones_ = std::move(bones);
        const int n = static_cast<int>(bones_.size());
        alias_.assign(n, -1);
        tag_.assign(n, 0);
        fix_.assign(n, Q{});
        bind_.rot.assign(n, Q{});
        bind_.pos.assign(n, V3{});
        twists_.clear();
        for (int b = 0; b < n; ++b) {
            if (bones_[b].parent >= b) return false;
            for (int k = 0; k < b && alias_[b] < 0; ++k)
                if (alias_[k] < 0 && bones_[k].name == bones_[b].name) alias_[b] = k;
            Forward(bind_, b, bones_[b].rot);
        }
        neck_ = Find("j_neck");
        head_ = Find("j_head");
        if (neck_ < 0 || head_ < 0 || bones_[head_].parent != neck_) neck_ = head_ = -1;
        root_ = Find("j_mainroot");
        if (root_ < 0) root_ = Find("pelvis");
        if (root_ < 0) return false;
        int mapped = 0;
        for (const Map& m : Table()) mapped += MapBone(m);
        StraightenSpine();
        AddTwist("j_wristtwist_", "j_elbow_", "j_wrist_", 0.5f);
        AddTwist("j_shouldertwist_", "j_clavicle_", "j_shoulder_", -0.5f);
        AddTwist("j_hiptwist_", "pelvis", "j_hip_", -0.5f);
        const int hip = Find("j_hip_le"), knee = Find("j_knee_le"), ankle = Find("j_ankle_le");
        const int required[] = { hip, knee, ankle, Find("j_hip_ri"), Find("j_ankle_ri"), Find("j_spine4"),
                                 Find("j_shoulder_le"), Find("j_shoulder_ri") };
        for (int b : required)
            if (b < 0) return false;
        const float leg = (len(bind_.pos[hip] - bind_.pos[knee]) + len(bind_.pos[knee] - bind_.pos[ankle])) / kInches;
        scale_ = std::fmax(0.70f, std::fmin(1.30f, leg / 0.86f)); // 0.86 m: the clips' own leg length
        feet_[0] = ankle;
        feet_[1] = Find("j_ankle_ri");
        feet_[2] = Find("j_ball_le");
        feet_[3] = Find("j_ball_ri");
        return mapped >= 20;
    }

    int Find(const char* name) const
    {
        for (size_t b = 0; b < bones_.size(); ++b)
            if (bones_[b].name == name) return static_cast<int>(b);
        return -1;
    }
    const std::vector<RigBone>& Bones() const { return bones_; }
    const Pose& Bind() const { return bind_; }
    float Scale() const { return scale_; } // of the clips' own size, to this character

    // Per clip: which clip entry drives each bone, and how far to move the body so the feet meet the ground.
    struct Binding {
        std::vector<int> entry;
        Q basis;            // clip space to model space
        std::vector<Q> fix; // turns the clip's bone axes into the game's
        float ground = 0.0f;
    };
    Binding Bind(const Clip& clip) const
    {
        Binding out;
        out.entry.assign(bones_.size(), -1);
        for (size_t b = 0; b < bones_.size(); ++b)
            for (size_t e = 0; tag_[b] && e < clip.entries.size(); ++e)
                if (clip.entries[e].tag == tag_[b]) out.entry[b] = static_cast<int>(e);
        out.basis = qnorm(mul(ModelBasis(), conj(clip.body))); // newer clips face backwards in their own space
        out.fix = fix_;
        for (size_t b = 0; clip.anatomical() && b < bones_.size(); ++b) {
            if (out.entry[b] < 0) continue;
            const Entry& e = clip.entries[out.entry[b]];
            out.fix[b] = qnorm(mul(ToStandard(e.tag), fix_[b]));
            if (e.flags & kBindDelta) out.fix[b] = qnorm(mul(clip.body, out.fix[b]));
        }
        if (clip.version >= 4) FitRest(clip, out);
        float lowest = 1e9f;
        Pose p;
        const uint32_t step = clip.anatomical() && (clip.flags & kClipGround) ? 1 : clip.frames / 400 + 1;
        for (uint32_t f = 0; f < clip.frames; f += step) {
            V3 off;
            std::vector<Q> q;
            clip.sample(f / clip.fps, off, q);
            if (clip.standing_only() && off.z * scale_ < -0.20f) continue;
            Evaluate(out, off, q, p);
            for (int foot : feet_)
                if (foot >= 0) lowest = std::fmin(lowest, p.pos[foot].z - bind_.pos[foot].z);
        }
        if (lowest < 1e8f) out.ground = std::fmax(-0.12f * kInches, std::fmin(0.15f * kInches, lowest));
        return out;
    }

    void Evaluate(const Clip& clip, const Binding& binding, float seconds, Pose& out) const
    {
        V3 off;
        std::vector<Q> q;
        clip.sample(seconds, off, q);
        Evaluate(binding, off, q, out);
    }

private:
    // Format 4 (VI Emotes 2.0): a rotation is the turn away from how the dancer stood at rest. So every bone of ours is first
    // put the way the dancer's was: turned the shortest way until it points along `dir`, and hands and fingers about their
    // own length until the palms face alike. Bones without a direction (hips, spine, head) stay as they are at rest, or
    // follow the bone they hang from. Then the clip's turns go on top. After upstream's own retargeting to GTA's skeleton.
    void FitRest(const Clip& clip, Binding& out) const
    {
        const size_t ne = clip.entries.size();
        std::vector<int> bone(ne, -1);
        for (size_t b = 0; b < bones_.size(); ++b)
            if (out.entry[b] >= 0) bone[out.entry[b]] = static_cast<int>(b); // (hips drive two bones: the last one, "pelvis")
        V3 palm[2];
        int hand[2] = {-1, -1};
        for (int side = 0; side < 2; ++side) {
            const std::string s = side ? "_ri" : "_le";
            const int index = Find(("j_index" + s + "_1").c_str()), pinky = Find(("j_pinky" + s + "_1").c_str());
            const int mid = Find(("j_mid" + s + "_1").c_str()), wrist = Find(("j_wrist" + s).c_str());
            hand[side] = wrist;
            if (index >= 0 && pinky >= 0 && mid >= 0 && wrist >= 0)
                palm[side] = norm(cross(bind_.pos[index] - bind_.pos[pinky], bind_.pos[mid] - bind_.pos[wrist]));
        }
        const auto under = [this](int b, int top) {
            for (; b >= 0; b = bones_[b].parent) if (b == top) return true;
            return false;
        };
        std::vector<Q> turn(ne);
        for (size_t e = 0; e < ne; ++e) {
            const Entry& en = clip.entries[e];
            const uint32_t mode = en.flags & kModeMask;
            const int parent = en.parent_entry, b = bone[e];
            if (mode == kAlignParent || b < 0) { // (parents come first in the file)
                if (parent >= 0 && parent < static_cast<int>(e)) turn[e] = turn[parent];
                if (b < 0) continue;
            } else if (mode == kAlignAxis && len(en.dir) > 0.5f) {
                int child = en.child_entry;
                for (int guard = 0; child >= 0 && guard < 64 && (bone[child] < 0 || bone[child] == b); ++guard) child = clip.entries[child].child_entry;
                if (child >= 0 && len(bind_.pos[bone[child]] - bind_.pos[b]) > 1e-3f) {
                    const V3 to = norm(rotate(out.basis, en.dir));
                    turn[e] = from_to(norm(bind_.pos[bone[child]] - bind_.pos[b]), to);
                    const int side = hand[0] >= 0 && under(b, hand[0]) ? 0 : hand[1] >= 0 && under(b, hand[1]) ? 1 : -1;
                    if (side >= 0 && len(en.palm) > 0.5f && len(palm[side]) > 0.5f) {
                        const V3 n = rotate(turn[e], palm[side]), m = rotate(out.basis, en.palm);
                        const V3 p = n - to * dot(n, to), r = m - to * dot(m, to);
                        if (len(p) > 1e-4f && len(r) > 1e-4f)
                            turn[e] = qnorm(mul(AxisAngle(to, std::atan2(dot(cross(norm(p), norm(r)), to), dot(norm(p), norm(r)))), turn[e]));
                    }
                }
            }
        }
        for (size_t b = 0; b < bones_.size(); ++b)
            if (out.entry[b] >= 0) out.fix[b] = qnorm(mul(conj(out.basis), mul(turn[out.entry[b]], bind_.rot[b])));
    }

    // From an anatomical clip's bone axes to a standard clip's. The right side mirrors the left.
    static Q ToStandard(uint32_t tag)
    {
        struct Turn { const char* bone; Q q; };
        static const Turn body[] = {
            {"SKEL_Pelvis", {0, 0.7071f, 0, 0.7071f}},
            {"SKEL_Spine1", {-0.0690f, 0.7037f, 0.0690f, -0.7037f}},
            {"SKEL_Spine3", {-0.1035f, 0.6995f, 0.1035f, -0.6995f}},
            {"SKEL_Spine5", {-0.1209f, -0.6967f, 0.1209f, 0.6967f}},
            {"SKEL_Neck0", {0, 0, 0.1233f, 0.9924f}},
            {"SKEL_Head", {0, 0, -0.0214f, 0.9998f}},
        };
        static const Turn left[] = {
            {"Clavicle", {0.0140f, 0, 0, 0.9999f}}, {"UpperArm", {0.0382f, 0, 0, 0.9993f}},
            {"Forearm", {0.1159f, 0, 0, 0.9933f}}, {"Hand", {0.1033f, 0.0559f, -0.1706f, 0.9783f}},
            {"Thigh", {-0.0215f, 0, 0, 0.9998f}}, {"Calf", {-0.0224f, 0, 0, 0.9997f}},
            {"Foot", {-0.0468f, 0, 0, 0.9989f}}, {"Toe0", {-0.0458f, 0.0107f, 0.2003f, 0.9786f}},
            {"Finger00", {0.1866f, 0, 0, 0.9824f}}, {"Finger01", {-0.0054f, 0, 0, 1}},
            {"Finger02", {-0.0052f, 0, -0.0201f, 0.9998f}},
            {"Finger11", {-0.5747f, 0, 0, 0.8184f}}, {"Finger12", {-0.5102f, 0, 0, 0.8601f}},
            {"Finger13", {-0.5090f, -0.0325f, -0.0533f, 0.8585f}},
            {"Finger21", {-0.6066f, 0, 0, 0.7950f}}, {"Finger22", {-0.5286f, 0, 0, 0.8489f}},
            {"Finger23", {-0.5233f, -0.0732f, -0.1177f, 0.8408f}},
            {"Finger31", {-0.6725f, 0, 0, 0.7401f}}, {"Finger32", {-0.6141f, 0, 0, 0.7892f}},
            {"Finger33", {-0.6099f, -0.0733f, -0.0946f, 0.7834f}},
            {"Finger41", {-0.7612f, 0, 0, 0.6485f}}, {"Finger42", {-0.7251f, 0, 0, 0.6887f}},
            {"Finger43", {-0.7211f, -0.0731f, -0.0704f, 0.6853f}},
        };
        for (const Turn& t : body) if (joaat(t.bone) == tag) return qnorm(t.q);
        for (const Turn& t : left) {
            if (joaat((std::string("SKEL_L_") + t.bone).c_str()) == tag) return qnorm(t.q);
            if (joaat((std::string("SKEL_R_") + t.bone).c_str()) == tag) return qnorm({-t.q.x, -t.q.y, t.q.z, t.q.w});
        }
        return {};
    }

    enum class Along { Child, Down, Forward };
    enum class Side { Left, Right, Up, Bend };
    struct Map {
        std::string bone, clipBone, child; // child: the joint this bone points at ("" = use `along`)
        Along along;
        Side side;
        V3 clipSide;       // the same side axis in the clip bone's own frame
        std::string bendA, bendB, bendC; // Side::Bend: three joints whose bind bend defines the axis
    };

    static std::vector<Map> Table()
    {
        const V3 z{0, 0, 1}, nz{0, 0, -1};
        std::vector<Map> t = {
            {"j_mainroot", "SKEL_Pelvis", "", Along::Down, Side::Right, z},
            {"pelvis", "SKEL_Pelvis", "", Along::Down, Side::Right, z},
            {"j_spinelower", "SKEL_Spine1", "j_spineupper", Along::Child, Side::Left, z},
            {"j_spineupper", "SKEL_Spine3", "j_spine4", Along::Child, Side::Left, z},
            {"j_spine4", "SKEL_Spine5", "j_neck", Along::Child, Side::Left, z},
            {"j_neck", "SKEL_Neck0", "j_head", Along::Child, Side::Left, z},
            {"j_head", "SKEL_Head", "", Along::Child, Side::Left, z},
        };
        for (int right = 0; right < 2; ++right) {
            const std::string s = right ? "ri" : "le", c = right ? "SKEL_R_" : "SKEL_L_";
            t.push_back({"j_hip_" + s, c + "Thigh", "j_knee_" + s, Along::Child, Side::Right, z});
            t.push_back({"j_knee_" + s, c + "Calf", "j_ankle_" + s, Along::Child, Side::Right, z});
            t.push_back({"j_ankle_" + s, c + "Foot", "j_ball_" + s, Along::Child, Side::Right, z});
            t.push_back({"j_ball_" + s, c + "Toe0", "", Along::Forward, Side::Right, z});
            t.push_back({"j_clavicle_" + s, c + "Clavicle", "j_shoulder_" + s, Along::Child, Side::Up,
                         right ? z : nz});
            const std::string sh = "j_shoulder_" + s, el = "j_elbow_" + s, wr = "j_wrist_" + s;
            t.push_back({sh, c + "UpperArm", el, Along::Child, Side::Bend, z, sh, el, wr});
            t.push_back({el, c + "Forearm", wr, Along::Child, Side::Bend, z, sh, el, wr});
            // The clip's finger bases sit 85 degrees rolled in the hand, so its knuckle axis is this in hand space.
            const std::string mid = "j_mid_" + s + "_";
            const V3 knuckles = rotate(AxisAngle({1, 0, 0}, (right ? 85.4f : -85.4f) / 57.29578f), nz);
            t.push_back({wr, c + "Hand", mid + "1", Along::Child, Side::Bend, knuckles, mid + "1", mid + "2", mid + "3"});
            const char* fingers[] = {"thumb", "index", "mid", "ring", "pinky"};
            for (int f = 0; f < 5; ++f)
                for (int j = 1; j <= 3; ++j) {
                    const std::string base = std::string("j_") + fingers[f] + "_" + s + "_";
                    t.push_back({base + std::to_string(j),
                                 c + "Finger" + std::to_string(f) + std::to_string(f == 0 ? j - 1 : j),
                                 j < 3 ? base + std::to_string(j + 1) : "", Along::Child, Side::Bend, nz,
                                 base + "1", base + "2", base + "3"});
                }
        }
        return t;
    }

    // The clips' spine is S-shaped: standing upright, its bones lean up to 17 degrees back and then 20 forward, while the
    // game's is nearly straight. Matching bone directions would bend that curve into the game's chest and neck, so the
    // torso is matched pose to pose: the clips' upright is the game's upright. The neck has no upright of its own to
    // measure and takes the chest's correction; the head keeps facing where the clip says.
    void StraightenSpine()
    {
        const int chest = Find("j_spine4");
        if (chest < 0 || neck_ < 0 || !tag_[chest] || !tag_[neck_]) return;
        const auto upright = [this](int b) { return qnorm(mul(ModelBasis(), ToStandard(tag_[b]))); };
        const Q lean = qnorm(mul(mul(upright(chest), fix_[chest]), conj(bind_.rot[chest])));
        for (const char* name : {"j_spinelower", "j_spineupper", "j_spine4"}) {
            const int b = Find(name);
            if (b >= 0 && tag_[b]) fix_[b] = qnorm(mul(conj(upright(b)), bind_.rot[b]));
        }
        // the same turn about the body's left-right axis, in the neck's own axes
        fix_[neck_] = qnorm(mul(fix_[neck_], mul(conj(bind_.rot[neck_]), mul(conj(lean), bind_.rot[neck_]))));
    }

    int MapBone(const Map& m)
    {
        const int b = Find(m.bone.c_str());
        if (b < 0) return 0;
        const Q toLocal = conj(bind_.rot[b]);
        V3 x; // where the bone points, model space
        const int child = m.child.empty() ? -1 : Find(m.child.c_str());
        if (!m.child.empty() && child < 0) return 0;
        if (child >= 0) x = bind_.pos[child] - bind_.pos[b];
        else if (m.along == Along::Down) x = {0, 0, -1};
        else if (m.along == Along::Forward) x = {1, 0, 0};
        else { // the last bone of a chain carries straight on from its parent, in the parent's own local direction
            const int p = bones_[b].parent;
            if (p < 0) return 0;
            x = rotate(bind_.rot[b], rotate(conj(bind_.rot[p]), bind_.pos[b] - bind_.pos[p]));
            if (m.bone == "j_head") x = {0, 0, 1};
        }
        V3 side = m.side == Side::Left ? V3{0, 1, 0} : m.side == Side::Right ? V3{0, -1, 0} : V3{0, 0, 1};
        if (m.side == Side::Bend) {
            const int a = Find(m.bendA.c_str()), k = Find(m.bendB.c_str()), c = Find(m.bendC.c_str());
            if (a < 0 || k < 0 || c < 0) return 0;
            side = norm(cross(norm(bind_.pos[k] - bind_.pos[a]), norm(bind_.pos[c] - bind_.pos[k])));
            if (len(side) < 0.5f) return 0;
        }
        fix_[b] = qnorm(mul(FrameOf({1, 0, 0}, m.clipSide), conj(mul(toLocal, FrameOf(x, side)))));
        tag_[b] = joaat(m.clipBone.c_str());
        return 1;
    }

    // Skin-helper bones that spread a limb's roll along it. The game's own animations key them; here they take half.
    struct Twist {
        int bone, parent, limb;
        V3 axis;
        float share;
    };
    void AddTwist(const char* bone, const char* parent, const char* limb, float share)
    {
        for (const char* s : {"le", "ri"}) {
            const std::string p = parent[0] == 'p' ? std::string(parent) : std::string(parent) + s;
            const int b = Find((std::string(bone) + s).c_str()), l = Find((std::string(limb) + s).c_str());
            const int a = Find(p.c_str());
            if (b < 0 || l < 0 || a < 0 || bones_[l].parent != a) continue;
            twists_.push_back({b, a, l, norm(bones_[b].pos), share});
        }
    }
    float TwistAngle(const Pose& p, const Twist& t) const
    {
        const Q local = mul(conj(p.rot[t.parent]), p.rot[t.limb]);
        // Hand roll is measured in the forearm's frame, limb roll in the limb's own.
        Q d = t.share > 0 ? mul(local, conj(bones_[t.limb].rot)) : mul(conj(bones_[t.limb].rot), local);
        if (d.w < 0) d = {-d.x, -d.y, -d.z, -d.w};
        const float a = 2.0f * std::atan2(dot({d.x, d.y, d.z}, t.axis), d.w);
        // Fade out towards half a turn, where the direction flips and the skin would snap.
        const float fade = std::fmax(0.0f, std::fmin(1.0f, (3.0f - std::fabs(a)) / 1.0f));
        return a * fade;
    }

    void Forward(Pose& p, int b, Q local) const
    {
        const int up = bones_[b].parent;
        if (alias_[b] >= 0) {
            p.rot[b] = p.rot[alias_[b]];
            p.pos[b] = p.pos[alias_[b]];
        } else if (up < 0) {
            p.rot[b] = qnorm(local);
            p.pos[b] = bones_[b].pos;
        } else {
            p.rot[b] = qnorm(mul(p.rot[up], local));
            p.pos[b] = p.pos[up] + rotate(p.rot[up], bones_[b].pos);
        }
    }

    void Evaluate(const Binding& binding, V3 off, const std::vector<Q>& q, Pose& out) const
    {
        const Q basis = binding.basis;
        const int n = static_cast<int>(bones_.size());
        out.rot.resize(n);
        out.pos.resize(n);
        V3 o = rotate(basis, off) * scale_;
        o.x = std::fmax(-0.45f, std::fmin(0.45f, o.x)) * kInches;
        o.y = std::fmax(-0.45f, std::fmin(0.45f, o.y)) * kInches;
        o.z = std::fmax(-0.90f, std::fmin(0.55f, o.z)) * kInches - binding.ground;
        for (int b = 0; b < n; ++b) {
            Forward(out, b, bones_[b].rot);
            if (alias_[b] >= 0) continue;
            const int e = binding.entry[b];
            if (e >= 0 && e < static_cast<int>(q.size())) out.rot[b] = qnorm(mul(mul(basis, q[e]), binding.fix[b]));
            if (b == root_) out.pos[b] = V3{0, 0, bind_.pos[b].z} + o;
            if (b == head_) SpreadNeck(out);
        }
        for (const Twist& t : twists_)
            out.rot[t.bone] = qnorm(mul(out.rot[bones_[t.bone].parent],
                                        mul(AxisAngle(t.axis, TwistAngle(out, t) * t.share), bones_[t.bone].rot)));
    }

    // Some clips bend one neck joint very far (up to ~170 degrees), which tears the neck mesh and looks like the head
    // comes off. Past 45 degrees on either joint the whole neck-to-head turn is shared evenly by both joints (fully by
    // 75): the head still faces where the clip says, only the bend moves down the neck. Bone lengths do not change.
    void SpreadNeck(Pose& p) const
    {
        const int s = bones_[neck_].parent;
        if (s < 0) return;
        const Q bn = bones_[neck_].rot, bh = bones_[head_].rot;
        const auto angle = [](Q q) { return 2.0f * acosf(std::fmin(1.0f, std::fabs(q.w))) * 57.2957795f; };
        const Q dn = mul(conj(bn), mul(conj(p.rot[s]), p.rot[neck_]));
        const Q dh = mul(conj(bh), mul(conj(p.rot[neck_]), p.rot[head_]));
        const float worst = std::fmax(angle(dn), angle(dh));
        if (worst <= 45.0f) return;
        Q t = qnorm(mul(conj(bn), mul(conj(p.rot[s]), mul(p.rot[head_], conj(bh)))));
        if (t.w < 0) t = Q{-t.x, -t.y, -t.z, -t.w};
        const Q even = slerp(Q{}, t, 0.5f);
        const float w = std::fmin(1.0f, (worst - 45.0f) / 30.0f);
        const Q neck = slerp(dn, even, w * w * (3.0f - 2.0f * w));
        p.rot[neck_] = qnorm(mul(p.rot[s], mul(bn, neck)));
        p.pos[head_] = p.pos[neck_] + rotate(p.rot[neck_], bones_[head_].pos);
    }

    std::vector<RigBone> bones_;
    std::vector<int> alias_;
    std::vector<uint32_t> tag_;
    std::vector<Q> fix_;
    std::vector<Twist> twists_;
    Pose bind_;
    int root_ = -1, neck_ = -1, head_ = -1;
    int feet_[4] = {-1, -1, -1, -1};
    float scale_ = 1.0f;
};

} // namespace vip
