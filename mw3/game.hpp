// The Modern Warfare 3 side: finds the engine functions (by signature, single player only), builds a third-person body
// from models the level already has loaded, and hands the engine bone matrices for it and for dancing AI.
//
// The player's real entity is never touched. The body is this plugin's own DObj (the engine's "models + skeleton"
// object) on a made-up client entity, added to the scene next to the real ones. The skinning code asks the client
// pose function for matrices; for our objects the hook answers instead of the engine's animation code.
#pragma once
#include <windows.h>
#include <atomic>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include "iw5_rig.hpp"
#include "mw3ncp_plugin_api.h"
#include "mw3ncp_core_api.h"

namespace game {

using vip::Q;
using vip::V3;
typedef unsigned char u8;

inline const MW3NCP_PluginAPI* g_api;
inline const MW3NCP_CoreAPI* g_core;

struct BoneMatrix { Q q; V3 t; float weight; }; // DObjAnimMat; t is relative to the frame's view offset
static_assert(sizeof(BoneMatrix) == 32, "engine layout");

typedef u8* (*CalcPose_t)(u8* cent, u8* obj, const unsigned* partBits);
typedef unsigned long long (*AllocSkel_t)(u8* obj, const unsigned* partBits, u8** out);
typedef void (*AddPlayers_t)(int localClient, char pip);
typedef void (*AddDObj_t)(u8* obj, u8* cent, unsigned entnum, unsigned flags, const float* lightOrigin, float extra);
typedef void (*AddViewmodel_t)(void* obj, void* cent, unsigned num, unsigned flags, const float* light, float a, int b);
typedef void (*CalcView_t)(int localClient);
typedef u8* (*GetDObj_t)(int entnum, int localClient);
typedef const char* (*ScriptString_t)(unsigned id);
typedef u8* (*FindAsset_t)(unsigned type, const char* name);
typedef void (*EntityStep_t)(u8* ent);
typedef void (*EntityTime_t)(u8* ent, float seconds);
typedef int (*EntityMarks_t)(u8* ent, int notify);
typedef unsigned (*LocalPlayer_t)(unsigned localClient);
typedef u8* (*FindDvar_t)(const char* name);
typedef void (*SetDvarFloat_t)(u8* dvar, float value);

inline CalcPose_t o_CalcPose;
inline AddPlayers_t o_AddPlayers;
inline AddViewmodel_t o_AddViewmodel;
inline CalcView_t o_CalcView;
inline AllocSkel_t AllocSkel;
inline AddDObj_t AddDObj;
inline GetDObj_t GetDObj;
inline ScriptString_t ScriptString;
inline FindAsset_t FindAsset;
inline u8** g_session;                 // the online session; its Steam lobby is at +0x178
inline std::atomic<u8*> g_entities;    // the server's entities, known once one of them has been updated
inline EntityStep_t o_Think;   // the server's three steps for one entity: its behaviour,
inline EntityTime_t o_AnimTime; // the time its animation gets this frame,
inline EntityMarks_t o_AnimMarks; // and spending that time, which emits the markers scripts shoot on
inline LocalPlayer_t LocalPlayer; // which player slot is ours
inline FindDvar_t FindDvar;       // these two only serve the slow-motion wheel and may be missing
inline SetDvarFloat_t SetDvarFloat;
inline u8* g_cents;            // client entities, kCentStride apart
inline u8* g_ps;               // the local player's predicted state
inline float* g_viewAngles;
inline float* g_viewOrigin;    // refdef; the 3x3 axis follows, then the skeleton view offset at +0x34 bytes
inline u8* g_emptyString;      // the engine's id for "" (read when needed: it is set up after plugins load)

constexpr int kCentStride = 0x1a8, kMaxEntities = 0x800;
constexpr int kCentOrigin = 0x18, kCentAngles = 0x24, kCentType = 0xdc, kCentNumber = 0x160, kCentValid = 0x18c;
constexpr int kTypeActor = 0xD;
// Server entity
constexpr int kEntStride = 0x2a0, kEntClient = 0x110 /* starts with the player state */;
constexpr int kEntUses = 0x74 /* times the slot was freed */, kEntNumber = 0x84, kEntGround = 0x88, kEntActor = 0x118, kEntHealth = 0x16c, kEntLink = 0x1f0;
constexpr int kPsType = 4, kPsOrigin = 0x1c, kPsGround = 0x6c, kPsAngles = 0x10c, kPsHealth = 0x160;
constexpr unsigned kAssetXModel = 4;

template <typename T> inline T At(const void* p, size_t off)
{
    T v;
    memcpy(&v, static_cast<const u8*>(p) + off, sizeof(T));
    return v;
}
template <typename T> inline void Put(void* p, size_t off, T v) { memcpy(static_cast<u8*>(p) + off, &v, sizeof(T)); }

// ---- Resolving ---------------------------------------------------------------------------------------------------

inline u8* Scan(const char* what, const char* pattern)
{
    int count = 0;
    void* p = g_api->FindPattern(nullptr, pattern, &count);
    if (p && count == 1) return static_cast<u8*>(p);
    char line[160];
    sprintf_s(line, "[vi_emotes] %s: %d matches, expected 1", what, count);
    g_api->Log(line);
    return nullptr;
}
// The address a rip-relative instruction at fn+off refers to, after checking the instruction is the expected one.
inline u8* Rip(u8* fn, int off, const char* opcode, int opcodeLen, int insnLen)
{
    if (!fn || memcmp(fn + off, opcode, opcodeLen)) { g_api->Log("[vi_emotes] an engine function does not look as expected"); return nullptr; }
    return fn + off + insnLen + At<int>(fn, off + opcodeLen);
}

struct Targets { u8 *calcPose, *addPlayers, *addViewmodel, *calcView, *think, *animTime, *animMarks; };
inline bool Resolve(Targets& t)
{
    t.calcPose = Scan("pose", "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 49 8B D8 48 8B FA 48 8B F1 4C 8D 44 24 48");
    t.addPlayers = Scan("players", "48 8B C4 48 89 68 10 48 89 70 18 57 41 56 41 57");
    t.addViewmodel = Scan("viewmodel", "41 56 48 83 EC 40 F3 0F 10 4C 24 78 45 8B D1 41 83 E2 02");
    t.calcView = Scan("view", "40 55 56 48 81 EC A8 00 00 00 F6 05 ?? ?? ?? ?? 02");
    t.think = Scan("behaviour", "40 53 48 83 EC 20 8B 81 68 01 00 00 48 8B D9 85 C0 7E ?? 3B 05 ?? ?? ?? ?? 7F ?? 0F B6 81 43 01 00 00");
    t.animTime = Scan("animation time", "48 83 EC 38 0F 29 74 24 20 0F 28 F1 E8 ?? ?? ?? ?? 48 85 C0 74 0B 0F 28 CE 48 8B C8 E8 ?? ?? ?? ?? 0F 28 74 24 20 48 83 C4 38 C3");
    t.animMarks = Scan("animation markers", "81 A1 58 01 00 00 FF FF FB FF 44 8B C2");
    u8* session = Scan("session", "48 8B 05 ?? ?? ?? ?? 48 8B 80 78 01 00 00 C3"); // without it co-op is not shared
    g_session = session ? reinterpret_cast<u8**>(Rip(session, 0, "\x48\x8B\x05", 3, 7)) : nullptr;
    AllocSkel = reinterpret_cast<AllocSkel_t>(Scan("skeleton", "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 8B 35 ?? ?? ?? ??"));
    AddDObj = reinterpret_cast<AddDObj_t>(Scan("scene", "48 89 54 24 10 55 56 41 54 41 55 41 57 48 83 EC 40"));
    GetDObj = reinterpret_cast<GetDObj_t>(Scan("object", "48 63 C1 48 8D 0D ?? ?? ?? ?? 0F BF 0C 41 85 C9 74 14 8B C1 48 8D 0D ?? ?? ?? ?? 48 69 C0 B0 00 00 00 48 03 C1 C3 33 C0 C3 CC CC CC CC CC CC CC 48 63 C1"));
    ScriptString = reinterpret_cast<ScriptString_t>(Scan("strings", "85 C9 74 12 48 8B 05 ?? ?? ?? ?? 48 83 C0 04 C1 E1 04 48 03 C1 C3 33 C0"));
    FindAsset = reinterpret_cast<FindAsset_t>(Scan("assets", "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 48 8B EA 8B F1 8B D9 48 8B FA 66 90 0F BE 0F E8 ?? ?? ?? ?? 83 F8 5C 75 0F 6B DB 1F B8 2F 00 00 00 03 D8 48 FF C7 EB E4 85 C0 74 0A 6B DB 1F 03 D8 48 FF C7 EB D6 B8 09 A4 EE 31 48 8D 3D ?? ?? ?? ??"));
    LocalPlayer = reinterpret_cast<LocalPlayer_t>(Scan("local player", "80 3D ?? ?? ?? ?? 00 44 8B C1 75 03 8B C1 C3 33 D2"));
    FindDvar = reinterpret_cast<FindDvar_t>(Scan("settings", "48 89 5C 24 18 57 48 83 EC 20 48 89 6C 24 30 48 8B F9"));
    SetDvarFloat = reinterpret_cast<SetDvarFloat_t>(Scan("setting write", "40 53 48 83 EC 50 80 79 0C 01 48 8B D9 75 08 F3 0F 11 4C 24 20 EB ?? 0F 57 DB 4C 8D 05 ?? ?? ?? ?? F3 0F 5A D9 BA 20 00 00 00 48 8D 4C 24 30"));
    u8* create = Scan("object setup", "4C 8B DC 4D 89 4B 20 45 89 43 18 49 89 53 10 49 89 4B 08");
    if (!t.calcPose || !t.addPlayers || !t.addViewmodel || !t.calcView || !t.think || !t.animTime || !t.animMarks || !AllocSkel || !AddDObj || !GetDObj || !ScriptString || !FindAsset || !LocalPlayer || !create) return false;
    u8* firstOrigin = Rip(t.addPlayers, 0x1b, "\x48\x8D\x3D", 3, 7);
    g_ps = Rip(t.calcView, 0x16f, "\x48\x8D\x0D", 3, 7);
    g_viewAngles = reinterpret_cast<float*>(Rip(t.calcView, 0x33c, "\x4C\x8D\x3D", 3, 7));
    g_viewOrigin = reinterpret_cast<float*>(Rip(t.calcView, 0x46a, "\x4C\x8D\x25", 3, 7));
    u8* axis = Rip(t.calcView, 0x6ec, "\x48\x8D\x15", 3, 7);
    u8* empty = Rip(create, 0x376, "\x0F\xB7\x05", 3, 7);
    if (!firstOrigin || !g_ps || !g_viewAngles || !g_viewOrigin || !axis || !empty) return false;
    if (axis != reinterpret_cast<u8*>(g_viewOrigin) + 12) { g_api->Log("[vi_emotes] unexpected view layout"); return false; }
    g_cents = firstOrigin - 0x20;
    g_emptyString = empty;
    return true;
}

// ---- Matrices handed to the engine ---------------------------------------------------------------------------------

struct Body;
struct Override {
    u8* obj = nullptr;
    std::shared_ptr<Body> body;             // set for our own objects, which the engine's animation code must never see
    std::shared_ptr<const vip::Pose> pose;
    V3 origin;
    float yaw = 0, weight = 1;              // weight below 1 mixes with the engine's own pose
    std::shared_ptr<std::atomic<int>> done; // skeleton timestamp already filled
    std::shared_ptr<const std::vector<bool>> hidden; // bones of models not to be seen, or null
};
inline std::shared_mutex g_poseLock; // taken on the engine's worker threads: never call the engine while holding it
inline std::vector<Override> g_overrides;

inline Q YawQ(float deg) { return vip::AxisAngle({0, 0, 1}, deg / 57.2957795f); }

inline void Fill(BoneMatrix* out, const Override& o)
{
    const Q yaw = YawQ(o.yaw);
    const float* vo = g_viewOrigin + 13; // the refdef's view offset, which skeletons are relative to
    const V3 rel = o.origin - V3{vo[0], vo[1], vo[2]};
    for (size_t i = 0; i < o.pose->rot.size(); ++i) {
        BoneMatrix m = { vip::qnorm(vip::mul(yaw, o.pose->rot[i])), rel + vip::rotate(yaw, o.pose->pos[i]), 2.0f };
        if (o.weight < 1.0f) {
            m.q = vip::qnorm(vip::slerp(vip::qnorm(out[i].q), m.q, o.weight));
            m.t = out[i].t + (m.t - out[i].t) * o.weight;
        }
        // A matrix cannot shrink a model to nothing, so it goes far below the level. Only whole models are moved.
        if (o.hidden && (*o.hidden)[i]) m.t.z -= 20000.0f;
        out[i] = m;
    }
}

// Runs on the engine's animation workers, with the object's own lock held by the caller.
inline u8* Hook_CalcPose(u8* cent, u8* obj, const unsigned* partBits)
{
    Override o;
    {
        std::shared_lock<std::shared_mutex> l(g_poseLock);
        for (const Override& x : g_overrides) if (x.obj == obj) { o = x; break; }
    }
    const size_t bones = At<u8>(obj, 0x0E);
    if (!o.obj || (!o.body && o.pose->rot.size() != bones)) return o_CalcPose(cent, obj, partBits);
    unsigned all[6] = {};
    for (size_t i = 0; i < bones; ++i) all[i >> 5] |= 0x80000000u >> (i & 31);
    u8* out = nullptr;
    if (o.body) AllocSkel(obj, all, &out);
    else out = o_CalcPose(cent, obj, all); // returns the finished skeleton when this frame's is already there
    if (!out || o.done->load() == At<int>(obj, 0x78)) return out;
    Fill(reinterpret_cast<BoneMatrix*>(out), o);
    memset(obj + 0x60, 0xFF, 24); // every bone is calculated
    o.done->store(At<int>(obj, 0x78));
    return out;
}

// ---- Models and skeletons ------------------------------------------------------------------------------------------

struct XModels {
    std::vector<u8*> models;
    std::vector<u8> parents; // whole-object bone each model hangs from, 0xFF for none
    std::vector<std::string> names;
};
inline const char* ModelName(const u8* m) { return At<const char*>(m, 0); }
inline u8* FindModel(const char* name)
{
    u8* slot = FindAsset(kAssetXModel, name);
    return slot ? At<u8*>(slot, 8) : nullptr;
}

inline bool BuildBones(const XModels& x, std::vector<vip::RigBone>& out)
{
    out.clear();
    for (size_t m = 0; m < x.models.size(); ++m) {
        const u8* model = x.models[m];
        const int count = At<u8>(model, 8), roots = At<u8>(model, 9), base = static_cast<int>(out.size());
        const unsigned short* names = At<const unsigned short*>(model, 0x28);
        const u8* parents = At<const u8*>(model, 0x30);
        const BoneMatrix* bind = At<const BoneMatrix*>(model, 0x50);
        if (!count || !names || !bind || roots > count || (count > roots && !parents) || base + count > 0xC0) return false;
        for (int b = 0; b < count; ++b) {
            vip::RigBone r;
            const char* name = ScriptString(names[b]);
            r.name = name ? name : "";
            if (b < roots) {
                r.parent = x.parents[m] == 0xFF ? -1 : x.parents[m];
                r.rot = bind[b].q;
                r.pos = bind[b].t;
            } else {
                const int p = b - parents[b - roots];
                if (p < 0 || p >= b) return false;
                const Q inv = vip::conj(bind[p].q);
                r.parent = base + p;
                r.rot = vip::qnorm(vip::mul(inv, bind[b].q));
                r.pos = vip::rotate(inv, bind[b].t - bind[p].t);
            }
            out.push_back(r);
        }
    }
    return !out.empty();
}

// Reads an object's models. With bodyOnly it stops at the first weapon or accessory hung from a bone.
inline XModels ModelsOf(const u8* obj, bool bodyOnly)
{
    XModels x;
    const int n = At<u8>(obj, 0x0D);
    u8* const* models = At<u8* const*>(obj, 0xA8);
    if (!models) return x;
    const u8* parents = reinterpret_cast<const u8*>(models + n);
    for (int i = 0; i < n; ++i) {
        if (!models[i] || (bodyOnly && i > 0 && parents[i] != 0xFF)) break;
        x.models.push_back(models[i]);
        x.parents.push_back(parents[i]);
        x.names.push_back(ModelName(models[i]));
    }
    return x;
}

// Which bones belong to guns: models hung from a weapon tag, and anything (scopes, magazines) hung from those.
inline std::vector<bool> GunBones(const XModels& x, const std::vector<vip::RigBone>& bones)
{
    std::vector<bool> gun;
    for (size_t m = 0; m < x.models.size(); ++m) {
        const size_t parent = x.parents[m];
        bool is = false;
        if (parent < gun.size()) {
            is = gun[parent];
            for (const char* tag : { "tag_weapon", "tag_stowed", "tag_inhand", "tag_shield" })
                is = is || bones[parent].name.compare(0, strlen(tag), tag) == 0;
        }
        gun.insert(gun.end(), At<u8>(x.models[m], 8), is);
    }
    return gun;
}

// An object of our own, drawn by the engine like any other.
struct Body {
    alignas(16) u8 obj[0xB0];
    alignas(16) u8 cent[kCentStride];
    XModels x;
    std::vector<u8> modelMemory; // the engine's layout: the pointers, then one parent byte per model
    vip::Rig rig;
    std::vector<vip::RigBone> bones;
    std::shared_ptr<void> keep; // whatever the models need to stay alive, when they are not the level's

    bool Build(const XModels& from, bool character)
    {
        x = from;
        if (x.models.empty() || !BuildBones(x, bones) || (character && !rig.Build(bones))) return false;
        const size_t n = x.models.size();
        modelMemory.assign(n * 9, 0);
        memcpy(modelMemory.data(), x.models.data(), n * 8);
        memcpy(modelMemory.data() + n * 8, x.parents.data(), n);
        memset(obj, 0, sizeof(obj));
        memset(cent, 0, sizeof(cent));
        Put<unsigned short>(obj, 0x08, At<unsigned short>(g_emptyString, 0));
        Put<u8>(obj, 0x0C, 0x19);
        Put<u8>(obj, 0x0D, static_cast<u8>(n));
        Put<u8>(obj, 0x0E, static_cast<u8>(bones.size()));
        Put<float>(obj, 0x88, 60.0f);
        Put<void*>(obj, 0xA8, modelMemory.data());
        return true;
    }
    // A level change frees models: the same names must still lead to the same models before every use.
    bool StillLoaded() const
    {
        for (size_t i = 0; i < x.models.size(); ++i) if (FindModel(x.names[i].c_str()) != x.models[i]) return false;
        return !x.models.empty();
    }
    void AddToScene(V3 origin, float yawDeg, unsigned entnum)
    {
        Put(cent, kCentOrigin, origin);
        Put(cent, kCentAngles, V3{0, yawDeg, 0});
        const float light[3] = { origin.x, origin.y, origin.z + 40.0f };
        AddDObj(obj, cent, entnum, 0x504, light, 0.0f);
    }
};

inline u8* Cent(int i) { return g_cents + static_cast<size_t>(i) * kCentStride; }
inline bool IsLiveActor(const u8* c) { return (At<u8>(c, kCentValid) & 1) && At<int>(c, kCentType) == kTypeActor; }

// The body to wear: the level's own if it brings one for this (a model called vi_emotes_body), the co-op soldier where its
// models are loaded (Survival, Spec Ops), otherwise the nearest character's own.
inline std::string Wanted() // a level (or another plugin) can say which character the player is: the model's name in the setting vi_emotes_wear
{
    static u8* d = nullptr; if (!d && FindDvar) d = FindDvar("vi_emotes_wear"); const char* p = nullptr; char name[64] = {}; if (!d || !g_api->ReadMemory(d + 0x10, &p, 8) || !p || !g_api->ReadMemory(p, name, sizeof(name) - 1)) return {}; for (const char* c = name; *c; ++c) if (!isalnum(static_cast<unsigned char>(*c)) && *c != '_') return {}; return name;
}
inline std::unique_ptr<Body> MakePlayerBody(V3 near_)
{
    auto body = std::make_unique<Body>();
    if (const std::string own = Wanted(); !own.empty()) if (u8* m = FindModel(own.c_str())) {
        XModels x;
        x.models.push_back(m); x.parents.push_back(0xFF); x.names.push_back(own);
        if (body->Build(x, true)) return body;
    }
    if (u8* m = FindModel("vi_emotes_body")) {
        XModels x;
        x.models.push_back(m); x.parents.push_back(0xFF); x.names.push_back("vi_emotes_body");
        if (body->Build(x, true)) return body;
    }
    for (const char* name : { "mp_body_delta_elite_assault_bb", "body_delta_elite_assault_bb", "body_delta_elite_assault_aa", "body_delta_elite_assault_ab", "body_delta_elite_assault_ba" })
        if (u8* m = FindModel(name)) {
            XModels x;
            x.models.push_back(m); x.parents.push_back(0xFF); x.names.push_back(name);
            for (const char* head : { "head_delta_elite_a", "head_delta_elite_b", "head_delta_elite_c", "head_delta_elite_d" })
                if (u8* h = FindModel(head)) { x.models.push_back(h); x.parents.push_back(0xFF); x.names.push_back(head); break; }
            if (body->Build(x, true)) return body;
        }
    float best = 1e30f;
    XModels pick;
    for (int i = 0; i < kMaxEntities; ++i) {
        const u8* c = Cent(i);
        if (!IsLiveActor(c)) continue;
        const u8* obj = GetDObj(At<unsigned short>(c, kCentNumber), 0);
        const float d = vip::len(At<V3>(c, kCentOrigin) - near_);
        if (obj && d < best) { best = d; pick = ModelsOf(obj, true); }
    }
    if (!pick.models.empty() && body->Build(pick, true)) return body;
    return nullptr;
}

} // namespace game
