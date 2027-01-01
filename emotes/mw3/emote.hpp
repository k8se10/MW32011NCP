// The emote itself, on the game's client-frame thread: what the player and the party are doing, the poses handed to the
// engine each frame, movement while dancing, and the camera.
#pragma once
#include <algorithm>
#include <map>
#include "audio.hpp"
#include "beam.hpp"
#include "coop_link.hpp"
#include "engine_sound.hpp"
#include "game.hpp"
#include "licensed.hpp"
#include "loop_fix.hpp"
#include "prop_engine.hpp"
#include "settings.hpp"

namespace emote {

using game::At;
using game::g_api;
using game::g_core;
using vip::V3;

constexpr float kMusicGain = 0.55f;
constexpr double kBlend = 0.2;
constexpr float kRunSpeed = 190.0f; // units per second at full stick, what forwardmove 127 means
constexpr int kJump = 0x400, kAttack = 0x1;

inline void Toast(const std::string& text) { g_core->ShowToast(text.c_str(), 2500); }

inline double RealTime()
{
    static const LARGE_INTEGER f = [] { LARGE_INTEGER x; QueryPerformanceFrequency(&x); return x; }();
    LARGE_INTEGER n;
    QueryPerformanceCounter(&n);
    return static_cast<double>(n.QuadPart) / f.QuadPart;
}

// ---- Shared with the render thread -----------------------------------------------------------------------------------

enum class Cmd { Play, Stop, Reset, Sync, Again }; // Again: stop, or repeat the last emote
struct Command { Cmd kind; media::Emote emote; };
inline std::mutex g_shared; // guards the next block
inline std::vector<Command> g_commands;
inline std::string g_statusEmote;
inline int g_statusDancers = 0;

inline void Post(Cmd kind, const media::Emote& e = {})
{
    std::lock_guard<std::mutex> l(g_shared);
    g_commands.push_back({ kind, e });
}

inline std::mutex g_audioLock;
inline audio::Player g_audio;      // the emotes' own player, where the game's sound engine is not to be had
inline esound::Music g_engineMusic; // through the game's own sound engine: main thread only
inline std::atomic<bool> g_inEngine{false};
inline std::atomic<float> g_musicFade{1.0f}; // distance part of the volume
inline std::atomic<double> g_lastTick{-100.0};  // real time of the last client frame
inline std::atomic<bool> g_wantSlow{false};

// Party guests stand still and stop fighting: the server skips their behaviour and animation steps, and the engine's AI
// only fires on animation markers. Written by the game thread, read and updated by the server's frame.
enum { kNotHeld, kAsked, kHeld, kLeft }; // kLeft: hurt, dead or riding something, so out of this party
inline std::atomic<int> g_hold[game::kMaxEntities];
inline std::atomic<int> g_holdHealth[game::kMaxEntities], g_holdUses[game::kMaxEntities]; // at the first server look
inline std::atomic<double> g_holdSince[game::kMaxEntities];
inline std::atomic<const game::u8*> g_holdEnt[game::kMaxEntities];

// Movement held for the emote, and what the player is really pressing; see OnPmove.
enum { kFree, kHold, kWalk };
inline std::atomic<int> g_control{kFree}, g_walkForward{0}, g_walkRight{0};
// The same for the co-op partner, whose movement the host works out.
inline std::atomic<int> g_partnerControl{kFree}, g_partnerForward{0}, g_partnerRight{0};
inline std::atomic<double> g_partnerHeard{-100.0}; // real time of their last message
inline std::atomic<int> g_slot{0};                 // which of the two players we are; 0 is the host
inline std::atomic<int> g_rawForward{0}, g_rawRight{0}, g_rawButtons{0};

// ---- State (game thread only) ----------------------------------------------------------------------------------------

struct Prop { props::Def def; props::Track track; propgpu::GpuPtr gpu; };
struct Loaded {
    media::Emote emote;
    vip::Clip stand, move;
    bool hasMove = false;
    std::shared_ptr<audio::Music> music;
    std::atomic<int> state{0}; // 1 ready, 2 failed
    std::vector<Prop> props;
    std::atomic<bool> propsRead{false}; // they come a moment after the emote itself
};
typedef std::shared_ptr<Loaded> LoadedPtr;

struct Skeleton { vip::Rig rig; bool ok = false; std::shared_ptr<const std::vector<bool>> guns; };
struct Bound { // one clip fitted to one skeleton, worked out on a thread of its own
    LoadedPtr owner; // keeps the clip alive
    const vip::Clip* clip = nullptr;
    std::shared_ptr<Skeleton> skeleton;
    vip::Rig::Binding binding;
    std::atomic<bool> ready{false};
};
struct Guest {
    double since = 0, lastTime = 0;
    V3 last;
    bool moving = false;
    std::shared_ptr<std::atomic<int>> done;
};
struct Retired { game::Override o; int frames; };

inline double g_now = 0, g_lastReal = 0; // g_now: seconds of unpaused play
inline int g_lastPsTime = 0;

inline LoadedPtr g_pending;         // chosen, still loading
inline bool g_pendingParty = false; // chosen by the party key: everyone starts together
inline LoadedPtr g_current, g_last; // what the player is doing, and did last
inline double g_start = 0, g_walkStart = 0, g_stillSince = 0, g_moveSince = 0, g_camSince = 0, g_fadeStart = 0;
inline bool g_walking = false;
inline float g_yaw = 0;
inline int g_health = 0, g_heldButtons = 0;
inline std::shared_ptr<game::Body> g_body, g_chair, g_props; // g_props: one object with a bone and a model per prop
inline std::vector<std::shared_ptr<propgpu::Model>> g_propModels;
inline LoadedPtr g_propsOf;
inline std::shared_ptr<Skeleton> g_bodySkeleton;
inline std::shared_ptr<const vip::Pose> g_pose, g_fadeFrom;

// The co-op partner, as they last described themselves.
struct Partner {
    coop::Wire said = {};
    LoadedPtr emote;
    std::string failed; // an emote we do not have
    double start = 0, since = 0;
    float yaw = 0;
    std::shared_ptr<std::atomic<int>> done;
};
// What other players in the same level do (see "Friends" below).
struct Me { unsigned emote; float since, yaw; unsigned walks; };
struct FriendList { unsigned n; struct { unsigned short body, walks; unsigned emote; float since, yaw; } all[16]; };
struct Friend { LoadedPtr emote; unsigned number = 0, missing = 0; int shot = 0; /* which of the beams is theirs */ double start = 0, seen = 0; float yaw = 0; std::shared_ptr<std::atomic<int>> done; };
inline std::map<unsigned, Friend> g_friends; // by the body's entity number

inline coop::Link g_link;
inline Partner g_partner;
inline bool PartnerActive() { return g_link.partner && g_lastReal - g_partnerHeard < 3.0; }

// Both players share one party. Whoever changed it last (the host, if at once) decides.
inline unsigned g_partySerial = 0;
inline int g_partyOwner = 0;          // the slot of the player it is around
inline LoadedPtr g_partyJoining;      // the partner's party, still loading
inline double g_partyJoiningStart = 0;
inline std::vector<unsigned short> g_guestNumbers; // who the host is holding, for the partner

inline bool g_party = false;
inline LoadedPtr g_partyEmote;
inline double g_partyStart = 0;
struct Dancer { V3 at; float open = -1; }; // open: how little the level is in the way, -1 before the first look
inline std::map<unsigned, Dancer> g_dancers; // party guests by entity number, also while out of view
inline std::map<int, Guest> g_guests; // by client entity

inline std::vector<Retired> g_retired; // our own objects stay known to the hook until the engine is done with them
inline std::vector<std::shared_ptr<Bound>> g_bounds;
inline std::map<std::string, std::shared_ptr<Skeleton>> g_skeletons;

// ---- Loading ---------------------------------------------------------------------------------------------------------

inline void LoadProps(Loaded& l)
{
    const auto all = props::ReadList();
    const auto mine = all.find(l.emote.id);
    if (mine == all.end()) return;
    for (const props::Def& d : mine->second) {
        Prop p;
        p.def = d;
        for (const Prop& other : l.props) if (other.def.SameMesh(d)) p.gpu = other.gpu;
        auto mesh = std::make_shared<props::Mesh>();
        std::shared_ptr<const props::Motion> motion;
        bool ok = props::ReadTrack(d.motion, p.track) && (p.gpu || props::ReadMesh(d, *mesh));
        if (ok && !p.gpu && !d.parts.empty()) ok = (motion = props::ReadMotion(d, *mesh)) != nullptr;
        if (ok) {
            if (!p.gpu) p.gpu = propgpu::Upload(mesh, motion);
            l.props.push_back(std::move(p));
        } else g_api->Log(("[vi_emotes] this prop could not be read: " + d.model).c_str());
    }
    l.propsRead = true;
}

inline LoadedPtr Load(const media::Emote& e, bool byIdOnly = false) // byIdOnly: the rest comes from our own list
{
    auto l = std::make_shared<Loaded>();
    l->emote = e;
    const bool wantMusic = Get(MusicOn) != 0;
    std::thread([l, wantMusic, byIdOnly] {
        std::string err;
        if (byIdOnly) {
            const auto list = media::LoadCatalog(true);
            const auto mine = std::find_if(list.begin(), list.end(), [&](const media::Emote& x) { return x.id == l->emote.id; });
            if (mine == list.end()) { l->state = 2; return; }
            l->emote = *mine;
        }
        if (!l->stand.load(media::Pose(l->emote).c_str(), err)) { l->state = 2; return; }
        l->hasMove = l->emote.move && l->move.load(media::MovePose(l->emote).c_str(), err);
        const double full = l->stand.duration() - l->stand.intro_duration();
        const bool fortnite = l->emote.extra && !l->emote.id.compare(0, 3, "fn_"); // the collection's own conversions
        const loopfix::Dance dance = fortnite ? loopfix::FixClip(l->stand) : loopfix::Dance();
        if (wantMusic) {
            auto m = std::make_shared<audio::Music>();
            m->hasIntro = m->intro.Load(media::EmoteFile(l->emote, L"intro.wav"));
            m->hasLoop = m->loop.Load(media::EmoteFile(l->emote, L"loop.wav"));
            if (dance.found) loopfix::Retime(l->stand, loopfix::FixSong(*m, dance, dance.doubled && std::fabs(m->loop.Seconds() - full) < 0.05));
            else if (m->hasLoop && l->stand.loop && fortnite) loopfix::KeepStep(l->stand, m->loop);
            else if (m->hasLoop && l->stand.loop) m->loop.FitLoop(l->stand.duration() - l->stand.intro_duration());
            l->music = m;
        }
        l->state = 1;
        if (l->emote.extra && Get(Props)) LoadProps(*l);
    }).detach();
    return l;
}

inline std::shared_ptr<Bound> Fit(const LoadedPtr& owner, const vip::Clip* clip, const std::shared_ptr<Skeleton>& skeleton)
{
    for (auto& b : g_bounds) if (b->clip == clip && b->skeleton == skeleton) return b;
    auto b = std::make_shared<Bound>();
    b->owner = owner;
    b->clip = clip;
    b->skeleton = skeleton;
    g_bounds.push_back(b);
    std::thread([b] { b->binding = b->skeleton->rig.Bind(*b->clip); b->ready = true; }).detach();
    return b;
}

// Everyone wearing the same models shares one skeleton.
inline std::shared_ptr<Skeleton> SkeletonOf(const game::u8* obj)
{
    const game::XModels x = game::ModelsOf(obj, false);
    std::string key;
    for (size_t i = 0; i < x.models.size(); ++i) {
        char part[40];
        sprintf_s(part, "|%p:%d:", static_cast<void*>(x.models[i]), x.parents[i]);
        key += part + x.names[i];
    }
    auto& s = g_skeletons[key];
    if (!s) {
        s = std::make_shared<Skeleton>();
        std::vector<vip::RigBone> bones;
        s->ok = game::BuildBones(x, bones) && bones.size() == At<game::u8>(obj, 0x0E) && s->rig.Build(bones);
        if (s->ok) s->guns = std::make_shared<const std::vector<bool>>(game::GunBones(x, bones));
    }
    return s;
}

// ---- Starting and stopping -------------------------------------------------------------------------------------------

inline V3 PlayerOrigin() { return At<V3>(game::g_ps, game::kPsOrigin); }
inline bool Grounded() { return At<int>(game::g_ps, game::kPsGround) != 0x7ff; }
inline bool Alive() { return At<int>(game::g_ps, game::kPsHealth) > 0 && At<int>(game::g_ps, game::kPsType) == 0; }
inline bool CanEmote() { return Alive() && Grounded(); }

// A level made for an event (it brings vi_emotes_body with it) runs to its own music: there every emote is silent, the partner's and
// the wheel's sounds too. The music keeps its place, unheard.
inline std::atomic<bool> g_eventLevel{false};
inline float MusicVolume() { return g_eventLevel ? 0.0f : kMusicGain * Get(Volume) / 100.0f * g_musicFade; }
inline LoadedPtr g_playing; // whose music it is
inline double g_musicAt = 0;  // when it began, on the clock of g_now
inline bool Muted(const media::Emote& e) { return !Get(MusicOn) || (!Get(LicensedSongs) && licensed::Is(e.id)); }
inline void StartMusic(const LoadedPtr& l, double at = 0)
{
    g_playing = l;
    g_musicFade = g_current ? 1.0f : 0.0f; // somebody else's fades in
    g_musicAt = g_now - at;
    g_inEngine = esound::Look();
    std::lock_guard<std::mutex> a(g_audioLock);
    if (g_inEngine || Muted(l->emote)) g_audio.Stop(); // in the engine it begins with PlaceMusic, which knows where it comes from
    else g_audio.Play(l->music, MusicVolume(), at);
}
inline void StopMusic()
{
    g_playing.reset();
    g_engineMusic.Stop();
    std::lock_guard<std::mutex> a(g_audioLock);
    g_audio.Stop();
}

inline void Retire(std::shared_ptr<game::Body>& body)
{
    if (body)
        for (const game::Override& o : game::g_overrides)
            if (o.body == body) { g_retired.push_back({ o, 10 }); break; }
    body.reset();
}

inline void DropProps()
{
    Retire(g_props);
    g_propModels.clear();
    g_propsOf.reset();
}

inline void StopPlayer()
{
    DropProps();
    g_current.reset();
    g_walking = false;
    g_control = kFree;
    g_fadeFrom.reset();
    g_pose.reset();
    Retire(g_body);
    Retire(g_chair);
}
inline void ReleaseGuests()
{
    g_dancers.clear();
    for (auto& h : g_hold) h = kNotHeld;
}
inline void AskToHold(unsigned number)
{
    if (number >= game::kMaxEntities || g_hold[number] != kNotHeld) return;
    g_holdSince[number] = RealTime();
    g_holdUses[number] = -1;
    g_hold[number] = kAsked;
}
inline void ClearParty()
{
    ReleaseGuests();
    g_party = false;
    g_partyEmote.reset();
    g_partyJoining.reset();
    g_guests.clear();
    g_guestNumbers.clear();
}
inline void PartyChanged()
{
    ++g_partySerial;
    g_partyOwner = g_slot;
}
inline void EndParty()
{
    if (g_party || g_partyEmote || g_partyJoining) PartyChanged();
    ClearParty();
}
inline void ResetAll()
{
    g_pending.reset();
    EndParty();
    StopPlayer();
    StopMusic();
    g_partner.emote.reset();
    g_bounds.clear();
    g_skeletons.clear();
}

inline bool EnsureBody()
{
    static std::string worn; const std::string want = game::Wanted(); // (somebody else now: a new body, unless one is dancing in it)
    if (g_body && g_body->StillLoaded() && (want == worn || g_current)) return true;
    worn = want;
    Retire(g_body);
    std::shared_ptr<game::Body> b = game::MakePlayerBody(PlayerOrigin());
    if (!b) return false;
    g_body = b;
    g_bodySkeleton = std::make_shared<Skeleton>();
    g_bodySkeleton->rig = b->rig;
    g_bodySkeleton->ok = true;
    return true;
}

// Office Chariot's chair: whichever chair this level has loaded.
inline void MakeChair()
{
    std::vector<std::string> names = { "com_office_chair_black", "com_office_chair_blue", "com_office_chair",
                                       "furniture_chair_office", "com_restaurantchair_2", "com_restaurantchair_1",
                                       "com_folding_chair", "com_barstool" };
    if (g_core->GetMapState())
        for (int i = 0, n = g_core->GetMapEntityCount(); i < n; ++i) {
            MW3NCP_MapEntity e;
            if (g_core->GetMapEntity(i, &e) && strstr(e.model, "chair")) names.push_back(e.model);
        }
    for (const std::string& n : names)
        if (game::u8* m = game::FindModel(n.c_str())) {
            game::XModels x;
            x.models.push_back(m);
            x.parents.push_back(0xFF);
            x.names.push_back(n);
            auto c = std::make_shared<game::Body>();
            if (c->Build(x, false)) { g_chair = c; return; }
        }
    Toast("This level has no chair, so you get an invisible one");
}

// The emote's props as one object of our own, once every one of them is on the GPU.
inline void MakeProps()
{
    if (g_propsOf == g_current) return;
    DropProps();
    if (!g_current->propsRead || g_current->props.empty()) return;
    for (const Prop& p : g_current->props) {
        if (p.gpu->state == 0) return;
        if (p.gpu->state == 2) { g_propsOf = g_current; return; }
    }
    if (!propgpu::Room(g_current->props.size())) return; // the last emote's are still in use
    game::XModels x;
    float radius = 0;
    for (const Prop& p : g_current->props) {
        auto m = propgpu::Make(p.gpu, g_body->x);
        if (!m) { // no free material yet, or a level is loading: again next frame
            g_propModels.clear();
            return;
        }
        radius = std::max(radius, m->Radius());
        x.models.push_back(m->xmodel);
        x.parents.push_back(0xFF);
        x.names.push_back(p.def.model);
        g_propModels.push_back(m);
    }
    auto body = std::make_shared<game::Body>();
    if (body->Build(x, false)) {
        game::Put<float>(body->obj, 0x88, radius + 120.0f); // props can be well away from the dancer
        body->keep = std::make_shared<std::vector<std::shared_ptr<propgpu::Model>>>(g_propModels);
        g_props = body;
    }
    g_propsOf = g_current;
}

inline bool Choose(const LoadedPtr& l, bool party)
{
    if (g_slot != 0 && !PartnerActive()) { Toast("To emote in someone else's game, they need NCP with VI Emotes too"); return false; }
    if (!CanEmote()) { Toast("You can't emote right now"); return false; }
    g_core->RequestMapData(); // for the camera; returns at once when already asked
    if (beam::IsBeam(l->emote.id) && Get(BeamEffect)) g_core->RequestSceneAccess(); // in case it was off at the start
    g_pending = l;
    g_pendingParty = party;
    return true;
}

inline void StartPending()
{
    if (!g_pending || g_pending->state == 0) return;
    const LoadedPtr l = g_pending;
    if (l->state == 2) { g_pending.reset(); Toast("That emote could not be loaded"); return; }
    if (!CanEmote()) { g_pending.reset(); return; }
    if (!EnsureBody()) { g_pending.reset(); Toast("There is no character model to use here"); return; }
    const bool standReady = Fit(l, &l->stand, g_bodySkeleton)->ready;
    if (!standReady || (l->hasMove && !Fit(l, &l->move, g_bodySkeleton)->ready)) return;
    g_pending.reset();
    if (!g_current) {
        g_yaw = game::g_viewAngles[1];
        g_camSince = g_now;
        g_heldButtons = g_rawButtons;
    } else {
        g_fadeFrom = g_pose;
        g_fadeStart = g_now;
    }
    DropProps();
    g_current = g_last = l;
    g_start = g_now;
    g_walking = false;
    g_moveSince = g_stillSince = 0;
    g_health = At<int>(game::g_ps, game::kPsHealth);
    g_control = kHold;
    Retire(g_chair);
    if (l->emote.id == "officechariot" || !l->emote.id.compare(0, 18, "fn_office_chariot_")) MakeChair();
    if (Get(AutoJoin) || g_pendingParty) g_party = true;
    if (g_party) {
        ReleaseGuests(); // everyone is welcome again
        g_partyEmote = l;
        g_partyStart = g_now;
        g_partyJoining.reset();
        PartyChanged();
    }
    StartMusic(l);
    g_bounds.erase(std::remove_if(g_bounds.begin(), g_bounds.end(), [](const std::shared_ptr<Bound>& b) {
        for (const auto& f : g_friends) if (b->owner == f.second.emote) return false;
        return b->owner != g_current && b->owner != g_partyEmote && b->owner != g_partner.emote; }), g_bounds.end());
}

// ---- Every frame -----------------------------------------------------------------------------------------------------

// The same moment of the loop in another version of the clip.
inline double SamePhase(const vip::Clip& from, double t, const vip::Clip& to)
{
    const double introA = from.intro_duration(), loopA = from.duration() - introA;
    const double introB = to.intro_duration(), loopB = to.duration() - introB;
    const double phase = t > introA && loopA > 0.01 ? fmod(t - introA, loopA) / loopA : 0.0;
    return introB + phase * loopB;
}

inline float Turn(float from, float to, float most)
{
    const float d = remainderf(to - from, 360.0f);
    return from + std::max(-most, std::min(most, d));
}

inline void SetWalking(bool on)
{
    if (on == g_walking) return;
    const Loaded& l = *g_current;
    if (on) g_walkStart = g_now - SamePhase(l.stand, g_now - g_start, l.move);
    else g_start = g_now - SamePhase(l.move, g_now - g_walkStart, l.stand);
    g_walking = on;
    g_fadeFrom = g_pose;
    g_fadeStart = g_now;
    if (!on) g_control = kHold;
}

// Everything that ends or steers the player's emote. False when it ended.
inline bool Steer(float dt)
{
    const int health = At<int>(game::g_ps, game::kPsHealth);
    const bool hurt = health < g_health && !beam::IsBeam(g_current->emote.id); // the beam is for fighting: only death ends it
    // Off the ground for a moment is a step of the stairs or a kerb, and the emote goes on; longer than that is a fall.
    static double onGround = 0;
    if (Grounded() || g_now < onGround) onGround = g_now;
    if (hurt || !Alive() || g_now - onGround > 0.5) return false;
    if (g_slot != 0 && !PartnerActive()) return false; // nobody holds us on the host's side any more
    g_health = health;
    const Loaded& l = *g_current;
    if (!l.emote.loops && g_now - g_start > l.stand.duration() + 0.1) return false;

    const int f = g_rawForward, r = g_rawRight, buttons = g_rawButtons;
    const int pressed = buttons & ~g_heldButtons; // held since before the emote does not count
    g_heldButtons &= buttons;
    if (beam::IsBeam(l.emote.id)) { // Miku Miku Beam: no walking at all, only jump ends it, the left stick aims it
        if (pressed & kJump) return false;
        g_moveSince = 0;
        if (g_walking) SetWalking(false);
        g_control = kHold;
        MW3NCP_ControllerState cs{};
        // The left stick points where she faces, any way round, from the camera's view (down = towards the camera).
        if (g_core->GetControllerState(&cs) && cs.leftX * cs.leftX + cs.leftY * cs.leftY > 0.09f)
            g_yaw = Turn(g_yaw, game::g_viewAngles[1] + atan2f(-cs.leftX, cs.leftY) * 57.2957795f, 540.0f * dt);
        return true;
    }
    const bool walk = l.hasMove && (f > 24 || (l.emote.anyWay && (abs(f) > 24 || abs(r) > 24)));
    if (Get(MoveCancels)) {
        if (pressed & (kJump | kAttack)) return false;
        if (!walk && (abs(f) > 24 || abs(r) > 24)) {
            if (!g_moveSince) g_moveSince = g_now;
            if (g_now - g_moveSince > 0.12) return false;
        } else g_moveSince = 0;
    }
    if (walk) {
        g_stillSince = 0;
        SetWalking(true);
        // The emotes walk straight ahead: the body turns to the camera's direction, or to where the stick points when the
        // emote walks any way, and the movement follows the body.
        const float aim = l.emote.anyWay ? atan2f(static_cast<float>(-r), static_cast<float>(f)) * 57.2957795f : 0.0f;
        g_yaw = Turn(g_yaw, game::g_viewAngles[1] + aim, 540.0f * dt);
        const float off = remainderf(g_yaw - game::g_viewAngles[1], 360.0f) / 57.2957795f;
        const float speed = std::min(127.0f, l.emote.moveSpeed * vip::kInches / kRunSpeed * 127.0f);
        g_walkForward = static_cast<int>(lroundf(cosf(off) * speed));
        g_walkRight = static_cast<int>(lroundf(-sinf(off) * speed));
        g_control = kWalk;
    } else if (g_walking) {
        if (!g_stillSince) g_stillSince = g_now;
        if (g_now - g_stillSince > 0.07) SetWalking(false);
    }
    if (!g_walking && !Get(LockRotation)) g_yaw = Turn(g_yaw, game::g_viewAngles[1], 540.0f * dt);
    return true;
}

inline game::Override Own(const std::shared_ptr<game::Body>& body, std::shared_ptr<const vip::Pose> pose, V3 origin, float yaw)
{
    game::Override o;
    o.obj = body->obj;
    o.body = body;
    o.pose = pose;
    o.origin = origin;
    o.yaw = yaw;
    for (const game::Override& old : game::g_overrides) if (old.obj == o.obj) o.done = old.done;
    if (!o.done) o.done = std::make_shared<std::atomic<int>>(0);
    return o;
}

// Where each prop is at this moment of the clip: in a hand, or standing free around the dancer.
inline std::shared_ptr<const vip::Pose> PoseProps(const vip::Clip& clip, const vip::Rig::Binding& binding, float seconds)
{
    auto out = std::make_shared<vip::Pose>();
    const vip::Rig& rig = g_bodySkeleton->rig;
    const int hands[2] = { rig.Find("j_wrist_ri"), rig.Find("j_wrist_le") };
    for (const Prop& p : g_current->props) {
        V3 at, to{ 0, 0, -20000.0f }; // out of sight
        vip::Q turn, rot;
        if (p.track.Sample(clip, seconds, at, turn)) {
            p.gpu->Pose(p.track.Frame(clip, seconds) / clip.fps, clip.loop);
            const int hand = p.def.on == props::On::Root ? -1 : hands[p.def.on == props::On::LeftHand];
            if (p.def.on == props::On::Root) {
                rot = vip::mul(vip::ModelBasis(), turn);
                to = vip::rotate(vip::ModelBasis(), at) * vip::kInches;
            } else if (hand >= 0 && binding.entry[hand] >= 0) {
                // The track is in the clip's own hand axes: undo the turn that fitted them to this character's hand.
                const vip::Q frame = vip::qnorm(vip::mul(g_pose->rot[hand], vip::conj(binding.fix[hand])));
                rot = vip::mul(frame, turn);
                to = g_pose->pos[hand] + vip::rotate(frame, at) * (rig.Scale() * vip::kInches);
            }
        }
        out->rot.push_back(vip::qnorm(rot));
        out->pos.push_back(to);
    }
    return out;
}

inline void PosePlayer(std::vector<game::Override>& out)
{
    const Loaded& l = *g_current;
    const vip::Clip& clip = g_walking ? l.move : l.stand;
    const auto fit = Fit(g_current, &clip, g_bodySkeleton);
    const float seconds = static_cast<float>(g_now - (g_walking ? g_walkStart : g_start));
    if (fit->ready) {
        auto pose = std::make_shared<vip::Pose>();
        g_bodySkeleton->rig.Evaluate(clip, fit->binding, seconds, *pose);
        const float w = static_cast<float>((g_now - g_fadeStart) / kBlend);
        if (g_fadeFrom && w < 1.0f && g_fadeFrom->rot.size() == pose->rot.size())
            for (size_t i = 0; i < pose->rot.size(); ++i) {
                pose->rot[i] = vip::qnorm(vip::slerp(g_fadeFrom->rot[i], pose->rot[i], w));
                pose->pos[i] = g_fadeFrom->pos[i] + (pose->pos[i] - g_fadeFrom->pos[i]) * w;
            }
        g_pose = pose;
    }
    if (!g_pose) return;
    const V3 origin = PlayerOrigin();
    if (beam::IsBeam(l.emote.id) && !g_walking && fit->ready) beam::Follow(0, clip, g_bodySkeleton->rig, *g_pose, origin, g_yaw, seconds);
    out.push_back(Own(g_body, g_pose, origin, g_yaw));
    if (g_props && fit->ready) out.push_back(Own(g_props, PoseProps(clip, fit->binding, seconds), origin, g_yaw));
    if (!g_chair) return;

    // The chair stands under the thighs, turned the way the hips face.
    const vip::Rig& rig = g_bodySkeleton->rig;
    const int hl = rig.Find("j_hip_le"), hr = rig.Find("j_hip_ri"), kl = rig.Find("j_knee_le"), kr = rig.Find("j_knee_ri");
    const auto& p = g_pose->pos;
    V3 at{};
    float yaw = g_yaw;
    if (kr >= 0 && p[hl].z < rig.Bind().pos[hl].z - 8.7f) {
        at = (p[hl] + p[hr] + p[kl] + p[kr]) * 0.25f;
        at.x = std::max(-11.0f, std::min(11.0f, at.x));
        at.y = std::max(-11.0f, std::min(11.0f, at.y));
        at.z = 0;
        const V3 left = p[hl] - p[hr];
        yaw += atan2f(-left.x, left.y) * 57.2957795f;
    }
    auto chair = std::make_shared<vip::Pose>();
    for (const vip::RigBone& b : g_chair->bones) {
        const bool root = b.parent < 0;
        chair->rot.push_back(root ? b.rot : vip::qnorm(vip::mul(chair->rot[b.parent], b.rot)));
        chair->pos.push_back(root ? b.pos : chair->pos[b.parent] + vip::rotate(chair->rot[b.parent], b.pos));
    }
    out.push_back(Own(g_chair, chair, origin + vip::rotate(game::YawQ(g_yaw), at), yaw));
}

// Party mode: everyone in range is drawn dancing and held in place, see g_hold.
inline void PoseGuests(std::vector<game::Override>& out)
{
    if (!g_partyEmote) { g_guests.clear(); return; }
    const Loaded& l = *g_partyEmote;
    if (!l.emote.loops && g_now - g_partyStart > l.stand.duration() + 0.1) {
        g_partyEmote.reset();
        g_guests.clear();
        ReleaseGuests();
        return;
    }
    const bool hosting = g_slot == 0;
    std::vector<bool> listed(hosting ? 0 : game::kMaxEntities);
    if (!hosting) {
        const coop::Wire& w = g_partner.said;
        if (PartnerActive()) for (int i = 0; i < w.guestCount; ++i) if (w.guests[i] < game::kMaxEntities) listed[w.guests[i]] = true;
        for (int i = 0; i < game::kMaxEntities; ++i) if (!listed[i]) g_hold[i] = kNotHeld;
    }
    g_guestNumbers.clear();
    const V3 me = g_partyOwner == g_slot ? PlayerOrigin() : At<V3>(game::Cent(g_partyOwner), game::kCentOrigin);
    const float radius = Get(Radius) * vip::kInches;
    std::vector<std::pair<float, int>> around;
    for (int i = 0; i < game::kMaxEntities; ++i) {
        const game::u8* c = game::Cent(i);
        if (!game::IsLiveActor(c)) continue;
        const unsigned number = At<unsigned short>(c, game::kCentNumber);
        if (number >= game::kMaxEntities || g_hold[number] == kLeft) continue;
        const float d = vip::len(At<V3>(c, game::kCentOrigin) - me);
        if (hosting ? d <= radius : listed[number]) around.push_back({ d, i });
        else g_hold[number] = kNotHeld;
    }
    std::sort(around.begin(), around.end());
    while (hosting && static_cast<int>(around.size()) > Get(MaxDancers)) {
        g_hold[At<unsigned short>(game::Cent(around.back().second), game::kCentNumber)] = kNotHeld;
        around.pop_back();
    }
    std::map<int, Guest> kept;
    for (const auto& n : around) {
        const game::u8* c = game::Cent(n.second);
        AskToHold(At<unsigned short>(c, game::kCentNumber));
        g_guestNumbers.push_back(At<unsigned short>(c, game::kCentNumber));
        game::u8* obj = game::GetDObj(At<unsigned short>(c, game::kCentNumber), 0);
        if (!obj) continue;
        const auto skeleton = SkeletonOf(obj);
        if (!skeleton->ok) continue; // dogs and machines
        const V3 at = At<V3>(c, game::kCentOrigin);
        g_dancers[At<unsigned short>(c, game::kCentNumber)].at = at + V3{ 0, 0, 50 };
        Guest& g = kept[n.second];
        const auto old = g_guests.find(n.second);
        if (old != g_guests.end()) g = old->second;
        else { g.since = g.lastTime = g_now; g.last = at; g.done = std::make_shared<std::atomic<int>>(0); }
        if (g_now - g.lastTime > 0.1) {
            g.moving = vip::len(at - g.last) / (g_now - g.lastTime) > 25.0;
            g.last = at;
            g.lastTime = g_now;
        }
        const bool move = g.moving && l.hasMove;
        const vip::Clip& clip = move ? l.move : l.stand;
        const auto fit = Fit(g_partyEmote, &clip, skeleton);
        if (!fit->ready) { g.since = g_now; continue; }
        const double t = g_now - g_partyStart;
        auto pose = std::make_shared<vip::Pose>();
        skeleton->rig.Evaluate(clip, fit->binding, static_cast<float>(move ? SamePhase(l.stand, t, l.move) : t), *pose);
        game::Override o;
        o.obj = obj;
        o.pose = pose;
        o.origin = at;
        o.yaw = At<float>(c, game::kCentAngles + 4);
        o.weight = std::min(1.0f, static_cast<float>((g_now - g.since) / 0.3) + 0.02f);
        o.done = g.done;
        o.hidden = skeleton->guns;
        out.push_back(o);
    }
    g_guests.swap(kept);
}

// ---- The co-op partner ----------------------------------------------------------------------------------------------

inline void PartyFromPartner(const coop::Wire& w)
{
    const auto Order = [](unsigned serial, int owner) { return serial * 2ull + (owner == 0); };
    if (Order(w.partySerial, w.partyOwner) <= Order(g_partySerial, g_partyOwner)) return;
    g_partySerial = w.partySerial;
    g_partyOwner = w.partyOwner;
    ClearParty();
    if (!(w.flags & coop::kParty)) return;
    media::Emote e;
    e.id = w.party;
    g_partyJoining = Load(e, true);
    g_partyJoiningStart = g_now - w.partyElapsed;
}

inline void HearPartner(double real)
{
    static double nextLook = 0;
    static unsigned long long known = 0;
    g_slot = static_cast<int>(game::LocalPlayer(0)) & 1;
    if (real > nextLook) {
        nextLook = real + 1.0;
        g_link.Refresh(Get(CoopShare) != 0);
        if (g_link.partner != known) {
            known = g_link.partner;
            g_partner = {};
            g_partnerHeard = -100.0;
            if (known) Toast("Your co-op partner has VI Emotes too: emotes are shared");
        }
    }
    static coop::Wire w;
    for (int i = 0; i < 16; ++i) {
        const unsigned size = g_link.Receive(&w, sizeof(w));
        if (!size) break;
        if (!coop::Valid(w, size)) continue;
        Partner& p = g_partner;
        const bool fresh = real - g_partnerHeard > 3.0;
        if (!fresh && static_cast<int>(w.sequence - p.said.sequence) <= 0) continue; // overtaken by a newer one
        p.said = w;
        g_partnerHeard = real;
        if (w.flags & coop::kEmoting) {
            const double start = g_now - w.elapsed;
            if (!p.emote || p.emote->emote.id != w.emote) {
                if (p.failed != w.emote) {
                    media::Emote e;
                    e.id = w.emote;
                    p.emote = Load(e, true);
                    p.start = start;
                    p.since = g_now;
                    p.yaw = w.yaw;
                    p.done = std::make_shared<std::atomic<int>>(0);
                }
            } else if (fabs(start - p.start) > 0.35) p.start = start; // small differences are only the network
        } else { p.emote.reset(); p.failed.clear(); }
        PartyFromPartner(w);
        g_partnerForward = w.forward;
        g_partnerRight = w.right;
        g_partnerControl = w.flags & coop::kEmoting ? w.control : kFree;
    }
    if (!PartnerActive()) {
        g_partner.emote.reset();
        g_partnerControl = kFree;
        if (g_slot != 0 || g_partyOwner != g_slot) ClearParty();
    }
    if (g_partner.emote && g_partner.emote->state == 2) {
        g_partner.failed = g_partner.said.emote;
        g_partner.emote.reset();
        Toast("Your partner is doing an emote you don't have");
    }
    if (g_partyJoining && g_partyJoining->state) {
        const LoadedPtr l = g_partyJoining;
        g_partyJoining.reset();
        if (l->state == 1) {
            ReleaseGuests();
            g_partyEmote = l;
            g_partyStart = g_partyJoiningStart;
        }
    }
}

inline void TellPartner(double real)
{
    if (!g_link.partner) return;
    static coop::Wire w;
    static double last = 0;
    static unsigned sequence = 0;
    static std::string before;
    const LoadedPtr party = g_partyEmote ? g_partyEmote : g_partyJoining;
    // What must not get lost: starting, stopping, walking, and the party.
    char now[160];
    sprintf_s(now, "%p %d %d %p %u", static_cast<void*>(g_current.get()), g_walking, g_control.load(), static_cast<void*>(party.get()), g_partySerial);
    const bool changed = before != now;
    if (!changed && real - last < (g_current || party ? 0.1 : 1.0)) return;
    before = now;
    last = real;
    memset(&w, 0, sizeof(w));
    memcpy(w.magic, "VIE2", 4);
    w.sequence = ++sequence;
    w.yaw = remainderf(g_yaw, 360.0f);
    if (g_current) {
        w.flags |= coop::kEmoting | (g_walking ? coop::kWalking : 0);
        w.control = static_cast<game::u8>(g_control.load());
        w.forward = static_cast<signed char>(g_walkForward.load());
        w.right = static_cast<signed char>(g_walkRight.load());
        // Told as the time in the standing clip; see SamePhase for the walking one.
        w.elapsed = static_cast<float>(std::max(0.0, g_walking ? SamePhase(g_current->move, g_now - g_walkStart, g_current->stand) : g_now - g_start));
        strncpy_s(w.emote, g_current->emote.id.c_str(), _TRUNCATE);
    }
    w.partySerial = g_partySerial;
    w.partyOwner = static_cast<game::u8>(g_partyOwner);
    if (party && (g_partyEmote || g_partyJoining)) {
        w.flags |= coop::kParty;
        w.partyElapsed = static_cast<float>(std::max(0.0, g_now - (g_partyEmote ? g_partyStart : g_partyJoiningStart)));
        strncpy_s(w.party, party->emote.id.c_str(), _TRUNCATE);
        if (g_slot == 0) {
            w.guestCount = static_cast<unsigned short>(std::min<size_t>(coop::kMaxGuests, g_guestNumbers.size()));
            std::copy_n(g_guestNumbers.begin(), w.guestCount, w.guests);
        }
    }
    g_link.Send(&w, coop::kHeader + w.guestCount * 2u, changed);
}

// The partner's own character, dancing.
inline void PosePartner(std::vector<game::Override>& out, float dt)
{
    const unsigned slot = 1 - g_slot;
    Partner& p = g_partner;
    const game::u8* c = game::Cent(slot);
    game::u8* obj = nullptr;
    if (p.emote && p.emote->state == 1 && (At<game::u8>(c, game::kCentValid) & 1)) obj = game::GetDObj(At<unsigned short>(c, game::kCentNumber), 0);
    const auto skeleton = obj ? SkeletonOf(obj) : nullptr;
    if (!skeleton || !skeleton->ok) { g_dancers.erase(slot); return; }
    const Loaded& l = *p.emote;
    const V3 at = At<V3>(c, game::kCentOrigin);
    if (g_playing && g_playing->emote.id == l.emote.id) g_dancers[slot].at = at + V3{ 0, 0, 50 };
    else g_dancers.erase(slot);
    const bool move = (p.said.flags & coop::kWalking) && l.hasMove;
    const vip::Clip& clip = move ? l.move : l.stand;
    const auto fit = Fit(p.emote, &clip, skeleton);
    if (!fit->ready) { p.since = g_now; return; }
    const double t = g_now - p.start;
    p.yaw = Turn(p.yaw, p.said.yaw, 540.0f * dt);
    auto pose = std::make_shared<vip::Pose>();
    skeleton->rig.Evaluate(clip, fit->binding, static_cast<float>(move ? SamePhase(l.stand, t, l.move) : t), *pose);
    if (beam::IsBeam(l.emote.id) && !move) beam::Follow(1, clip, skeleton->rig, *pose, at, p.yaw, t);
    game::Override o;
    o.obj = obj;
    o.pose = pose;
    o.origin = at;
    o.yaw = p.yaw;
    o.weight = std::min(1.0f, static_cast<float>((g_now - p.since) / 0.3) + 0.02f);
    o.done = p.done;
    o.hidden = skeleton->guns;
    out.push_back(o);
}

// ---- Friends ---------------------------------------------------------------------------------------------------------
// Another plugin that brings more players together (a live event) carries what they do from one game to the other. Through
// NCP's shared blobs it reads what our player does here ("vi_emotes.me") and says who else dances what, on which body of
// the level ("vi_emotes.friends"). An emote goes as a number made of its name, so nothing that arrives is ever used as text.

inline unsigned NumberOf(const std::string& id) { unsigned h = 2166136261u; for (unsigned char c : id) h = (h ^ c) * 16777619u; return h ? h : 1; }
inline std::string NameOf(unsigned number) // empty: not known (yet)
{
    static std::map<unsigned, std::string> names;
    static std::atomic<int> state{ 0 };
    int none = 0;
    if (state.compare_exchange_strong(none, 1)) std::thread([] { for (const media::Emote& e : media::LoadCatalog(true)) names[NumberOf(e.id)] = e.id; state = 2; }).detach();
    if (state != 2) return {};
    const auto i = names.find(number);
    return i == names.end() ? std::string("?") : i->second;
}

inline void TellFriends()
{
    if (g_core->coreApiVersion < 2) return;
    Me me = {};
    if (g_current) {
        me.emote = NumberOf(g_current->emote.id);
        me.walks = g_walking;
        me.since = static_cast<float>(std::max(0.0, g_walking ? SamePhase(g_current->move, g_now - g_walkStart, g_current->stand) : g_now - g_start));
        me.yaw = remainderf(g_yaw, 360.0f);
    }
    static bool told = false;
    if (!me.emote && told) return;
    told = !me.emote;
    g_core->SharedBlobSet("vi_emotes.me", &me, sizeof(me));
}

inline void PoseFriends(std::vector<game::Override>& out, float dt)
{
    static FriendList f;
    if (g_core->coreApiVersion < 2 || g_core->SharedBlobGet("vi_emotes.friends", &f, sizeof(f)) != sizeof(f) || f.n > 16) f.n = 0;
    for (unsigned k = 0; k < f.n; ++k) {
        const auto& w = f.all[k];
        if (w.body >= game::kMaxEntities || !w.emote || !(w.since >= 0 && w.since < 36000) || !(w.yaw > -1e4f && w.yaw < 1e4f)) continue;
        Friend& p = g_friends[w.body];
        p.seen = g_now;
        const double start = g_now - w.since;
        if (p.number != w.emote) {
            const std::string id = NameOf(w.emote);
            if (id.empty() || p.missing == w.emote) continue;
            if (id == "?") { p.missing = w.emote; continue; } // one we do not have here: they stand there as the level has them
            media::Emote e;
            e.id = id;
            p.emote = Load(e, true);
            p.number = w.emote;
            p.start = start;
            p.yaw = w.yaw;
            p.done = std::make_shared<std::atomic<int>>(0);
        } else if (fabs(start - p.start) > 0.25) p.start = start;
        else p.start += (start - p.start) * std::min(1.0, dt * 2.0);
        if (!p.emote || p.emote->state != 1) continue;
        const game::u8* c = game::Cent(w.body);
        game::u8* obj = (At<game::u8>(c, game::kCentValid) & 1) ? game::GetDObj(At<unsigned short>(c, game::kCentNumber), 0) : nullptr;
        const auto skeleton = obj ? SkeletonOf(obj) : nullptr;
        if (!skeleton || !skeleton->ok) continue;
        const Loaded& l = *p.emote;
        const bool move = w.walks && l.hasMove;
        const vip::Clip& clip = move ? l.move : l.stand;
        const auto fit = Fit(p.emote, &clip, skeleton);
        if (!fit->ready) continue;
        const double t = g_now - p.start;
        p.yaw = Turn(p.yaw, w.yaw, 540.0f * dt);
        auto pose = std::make_shared<vip::Pose>();
        skeleton->rig.Evaluate(clip, fit->binding, static_cast<float>(move ? SamePhase(l.stand, t, l.move) : t), *pose);
        game::Override o;
        o.obj = obj;
        o.pose = pose;
        o.origin = At<V3>(c, game::kCentOrigin);
        o.yaw = p.yaw;
        o.done = p.done;
        out.push_back(o);
        if (beam::IsBeam(l.emote.id) && !move) { // it is to be seen, but hurts nothing: whoever fires it does that in their own game
            for (int s = 2; s < beam::kMost && !p.shot; ++s)
                if (std::none_of(g_friends.begin(), g_friends.end(), [s](const auto& f) { return f.second.shot == s; })) p.shot = s;
            if (p.shot) beam::Follow(p.shot, clip, skeleton->rig, *pose, o.origin, p.yaw, t);
        }
    }
    for (auto i = g_friends.begin(); i != g_friends.end();) i = g_now - i->second.seen > 0.3 ? g_friends.erase(i) : std::next(i);
}

// ---- Where the music is ----------------------------------------------------------------------------------------------

struct Listener { V3 at, ahead, left, up; };
inline Listener Ears()
{
    const float* v = game::g_viewOrigin; // the camera, then its axes
    return { { v[0], v[1], v[2] }, { v[3], v[4], v[5] }, { v[6], v[7], v[8] }, { v[9], v[10], v[11] } };
}
// Metres to the level's nearest surface, or `most`.
inline float Reach(V3 from, V3 way, float most)
{
    const float o[3] = { from.x, from.y, from.z }, w[3] = { way.x, way.y, way.z };
    MW3NCP_MapHit hit;
    return g_core->RaycastMap(o, w, most * vip::kInches, &hit) ? hit.distance / vip::kInches : most;
}

// The listener's room, from one ray a frame: three towards a ceiling and eight around.
inline void FeelRoom(const Listener& ear, audio::Placement& p)
{
    static float reach[11] = { 40, 40, 40, 40, 40, 40, 40, 40, 40, 40, 40 };
    static int next = 0;
    const float a = next < 3 ? next * 2.0944f : (next - 3) * 0.7854f;
    reach[next] = Reach(ear.at, next < 3 ? V3{ cosf(a) * 0.35f, sinf(a) * 0.35f, 1 } : V3{ cosf(a), sinf(a), 0 }, 40);
    next = (next + 1) % 11;
    float roof = 0, walls = 0, size = 0;
    for (int i = 0; i < 11; ++i) {
        if (i < 3) roof += reach[i] < 12 ? 1 / 3.0f : 0; // higher up may be the sky
        else { walls += reach[i] < 25 ? 0.125f : 0; size += reach[i] / 8; }
    }
    p.echo = walls * (0.08f + 0.42f * roof);
    p.decay = 0.4f + std::min(40.0f, size) * 0.05f;
}

// The party's music comes from its dancers, all of those near enough at once. Each is at full volume within 4 m and silent
// beyond 45 m, and quieter and duller with a wall in between. Returns the volume.
inline float PartyMix(const Listener& ear, bool mapReady, float dt, audio::Placement& p)
{
    struct Near { float metres, gain; Dancer* dancer; };
    std::vector<Near> near_;
    for (auto d = g_dancers.begin(); d != g_dancers.end();) {
        const game::u8* ent = g_holdEnt[d->first];
        const int state = g_hold[d->first];
        const bool gone = d->first < 2 ? false : state == kNotHeld || state == kLeft ||
            (state == kHeld && (At<int>(ent, game::kEntUses) != g_holdUses[d->first] || At<int>(ent, game::kEntHealth) <= 0));
        if (gone) { d = g_dancers.erase(d); continue; }
        const float metres = vip::len(d->second.at - ear.at) / vip::kInches;
        const float k = std::max(0.0f, std::min(1.0f, 1.0f - (metres - 4.0f) / 41.0f));
        if (k > 0) near_.push_back({ metres, k * k, &d->second });
        ++d;
    }
    if (near_.empty()) return 0;
    std::sort(near_.begin(), near_.end(), [](const Near& a, const Near& b) { return a.metres < b.metres; });
    if (near_.size() > 16) near_.resize(16);

    // Walls: a few rays a frame, each to a slightly different spot so that a doorway or a fence counts as half open.
    static unsigned turn = 0;
    for (size_t i = 0; i < std::min<size_t>(4, near_.size()); ++i) {
        Dancer& d = *near_[++turn % near_.size()].dancer;
        const V3 spot = d.at + V3{ (turn * 37 % 25) - 12.0f, (turn * 53 % 25) - 12.0f, (turn * 71 % 31) - 15.0f };
        const float far_ = vip::len(spot - ear.at) / vip::kInches;
        const bool clear = !mapReady || far_ < 1 || Reach(ear.at, spot - ear.at, far_) >= far_ - 0.4f;
        d.open = d.open < 0 ? (clear ? 1.0f : 0.0f) : d.open + ((clear ? 1.0f : 0.0f) - d.open) * 0.15f;
    }

    float power[audio::kMaxSpeakers] = {}, total = 0, open = 0, loudest = 0;
    for (const Near& n : near_) {
        const V3 to = n.dancer->at - ear.at;
        const auto along = [&](V3 axis) { return (to.x * axis.x + to.y * axis.y + to.z * axis.z) / vip::kInches; };
        const float ahead = along(ear.ahead), clear = n.dancer->open < 0 ? 1.0f : n.dancer->open;
        const float w = n.gain * (0.35f + 0.65f * clear);
        float speakers[audio::kMaxSpeakers] = {};
        if (!g_audio.Aim(-along(ear.left), along(ear.up), ahead, speakers)) speakers[0] = speakers[1] = 0.7f;
        for (int s = 0; s < audio::kMaxSpeakers; ++s) power[s] += w * w * speakers[s] * speakers[s];
        // Ears hear less treble from behind, which is how front and back differ on two speakers.
        open += w * w * clear * (1 - 0.15f * std::max(0.0f, -ahead / std::max(1.0f, n.metres)));
        total += w * w;
        loudest = std::max(loudest, w);
    }
    for (int s = 0; s < audio::kMaxSpeakers; ++s) p.speakers[s] = sqrtf(power[s] / total);
    p.open = open / total;
    p.spread = std::max(0.25f, std::min(0.8f, 1 - (near_[0].metres - 1) / 3)); // surrounds you up close, and never one ear only
    return loudest;
}

// In the engine the music comes from the nearest dancer, and the engine does the rest: distance, direction, walls, echo, the player's volume settings.
inline void PlaceInEngine()
{
    if (!g_playing || Muted(g_playing->emote) || g_eventLevel) { g_engineMusic.Stop(); return; }
    unsigned who = esound::kNobody; V3 where{}; bool heard = g_current != nullptr || !Get(Spatial);
    if (!g_current) {
        const V3 ear = Ears().at; float nearest = 1e9f, now = 1e9f; unsigned best = esound::kNobody; V3 there{}, here{};
        for (auto d = g_dancers.begin(); d != g_dancers.end();) {
            const game::u8* ent = g_holdEnt[d->first]; const int state = g_hold[d->first];
            if (d->first >= 2 && (state == kNotHeld || state == kLeft || (state == kHeld && (At<int>(ent, game::kEntUses) != g_holdUses[d->first] || At<int>(ent, game::kEntHealth) <= 0)))) { d = g_dancers.erase(d); continue; }
            const float far_ = vip::len(d->second.at - ear); if (far_ < nearest) { nearest = far_; best = d->first; there = d->second.at; } if (d->first == g_engineMusic.Entity()) { now = far_; here = d->second.at; } ++d;
        }
        if (best == esound::kNobody) { g_engineMusic.Stop(); return; }
        if (!heard) { const bool stay = now < nearest * 1.5f + 80; who = stay ? g_engineMusic.Entity() : best; where = stay ? here : there; } // from one to the next only when that one is clearly nearer
    }
    const float volume = std::min(1.0f, kMusicGain * Get(Volume) / 100.0f);
    if (!g_engineMusic.On() || g_engineMusic.Lost() || g_engineMusic.Entity() != who) {
        static double last = -1; if (g_engineMusic.On() && g_engineMusic.Lost() && g_now - last < 1.0) return; last = g_now; // (taken by something louder: not again at once)
        if (!g_engineMusic.Play(g_playing->music, volume, std::max(0.0, g_now - g_musicAt), who, where)) { g_inEngine = false; esound::g_ready = 0; g_api->Log("[vi_emotes] the game's sound engine did not take the music: playing it ourselves"); StartMusic(g_playing, g_now - g_musicAt); }
    } else g_engineMusic.Volume(volume);
}

inline void PlaceMusic(float dt)
{
    if (g_inEngine) { PlaceInEngine(); return; }
    static audio::Placement p; // kept while nobody is near, so the sound fades out where it was
    const Listener ear = Ears();
    const bool mapReady = Get(Spatial) && g_core->GetMapState() == 2;
    std::lock_guard<std::mutex> l(g_audioLock);
    float volume = 1;
    if (g_current) { p.spread = 1; p.open = 1; }
    else volume = PartyMix(ear, mapReady, dt, p);
    if (mapReady) FeelRoom(ear, p);
    else p.echo = 0;
    if (!Get(Spatial)) { p.spread = 1; p.open = 1; }
    g_audio.Place(p, dt);
    // With nobody near enough it plays on silently, so it is still in time with the dance when someone is.
    const float step = dt * 2.0f;
    g_musicFade = g_current ? 1.0f : g_musicFade + std::max(-step, std::min(step, volume - g_musicFade));
}

inline void SlowMotion(bool on)
{
    // Never with a partner in the game (once seen, they count for the whole level: far away they are not in the picture the
    // game sends), and never in a level made for an event, which runs to its own music (it brings vi_emotes_body with it).
    static bool partner = false;
    static int lastTime = 0;
    const int time = At<int>(game::g_ps, 0);
    if (time < lastTime) partner = false; // another level
    lastTime = time;
    if ((At<game::u8>(game::Cent(1), game::kCentValid) & 1) || g_slot != 0 || g_link.partner) partner = true;
    if (partner || g_eventLevel) on = false;
    static bool active = false;
    static float before = 1.0f;
    if (on == active || !game::FindDvar || !game::SetDvarFloat) return;
    game::u8* d = game::FindDvar("timescale");
    if (!d || At<game::u8>(d, 0x0C) != 1) return; // expected to be a float setting
    if (on) before = At<float>(d, 0x10);
    game::SetDvarFloat(d, on ? 0.3f : before);
    active = on;
}

inline void Run(const Command& c)
{
    switch (c.kind) {
    case Cmd::Play: Choose(Load(c.emote), false); break;
    case Cmd::Stop: if (g_current) StopPlayer(); break;
    case Cmd::Again:
        if (g_current) StopPlayer();
        else if (g_last) Choose(g_last, false);
        break;
    case Cmd::Reset: ResetAll(); Toast("Emotes reset"); break;
    case Cmd::Sync:
        if (g_party || g_partyEmote) { EndParty(); Toast("Party over"); }
        else if (!g_last) Toast("Pick an emote first");
        else if (Choose(g_last, true)) Toast("Party mode: everyone dance");
        break;
    }
}

// The levels made for events are called so_ncp_...; by the body they bring only where the game's settings cannot be read.
inline bool EventLevel()
{
    const game::u8* d = game::FindDvar ? game::FindDvar("mapname") : nullptr;
    const char* name = d ? At<const char*>(d, 0x10) : nullptr;
    char is[8] = {};
    if (name && g_api->ReadMemory(name, is, 7)) {
        if (strcmp(is, "so_ncp_")) return false;
        int heard = 0; // a level of ours without a show can say that emotes are heard in it, as in any other
        return !(g_core->coreApiVersion >= 2 && g_core->SharedBlobGet("vi_emotes.heard_here", &heard, sizeof(heard)) == sizeof(heard) && heard);
    }
    return game::FindModel("vi_emotes_body") != nullptr;
}

inline void Tick()
{
    const double real = RealTime();
    const double dt = g_lastReal ? real - g_lastReal : 0.0;
    g_lastReal = real;
    g_lastTick = real;
    const bool paused = g_core->IsGameplayPaused() != 0;
    if (!paused) g_now += dt;

    const int psTime = At<int>(game::g_ps, 0);
    if (psTime + 1000 < g_lastPsTime) ResetAll(); // another level, or a reloaded checkpoint
    static bool looked = false; // once for every level, before anything is heard
    // Looked at again every second: as a level loads, the one before it is still there, and what was seen then stayed for the
    // whole level (after an event the emotes were silent in Survival, and after Survival an event had slow motion).
    static double nextLook = 0;
    if (!looked || psTime + 1000 < g_lastPsTime || dt > 3 || real >= nextLook) { looked = true; nextLook = real + 1; g_eventLevel = EventLevel(); }
    g_lastPsTime = psTime;

    std::vector<Command> commands;
    {
        std::lock_guard<std::mutex> l(g_shared);
        commands.swap(g_commands);
    }
    HearPartner(real);
    for (const Command& c : commands) Run(c);
    SlowMotion(g_wantSlow && !paused);
    StartPending();
    if (g_current && (!g_body || !g_body->StillLoaded())) ResetAll();
    if (g_chair && !g_chair->StillLoaded()) Retire(g_chair);
    if (g_current && !paused && !Steer(static_cast<float>(std::min(dt, 0.1)))) StopPlayer();

    if (!propgpu::Refresh(g_propModels)) DropProps();
    if (g_current) MakeProps();
    std::vector<game::Override> next;
    if (g_current) PosePlayer(next);
    const size_t own = next.size();
    PoseGuests(next);
    const float step = static_cast<float>(std::min(dt, 0.1));
    PosePartner(next, step);
    TellPartner(real);
    PoseFriends(next, step);
    TellFriends();
    for (Retired& r : g_retired) { next.push_back(r.o); --r.frames; }
    g_retired.erase(std::remove_if(g_retired.begin(), g_retired.end(), [](const Retired& r) { return r.frames <= 0; }), g_retired.end());

    // One emote's music at a time: our own, else the party's, else the partner's.
    const bool hearPartner = g_partner.emote && g_partner.emote->state == 1;
    const LoadedPtr music = g_current ? g_current : g_partyEmote ? g_partyEmote : hearPartner ? g_partner.emote : nullptr;
    if (!music) StopMusic();
    else {
        if (!g_playing || g_playing->emote.id != music->emote.id) StartMusic(music, g_now - (g_partyEmote ? g_partyStart : g_partner.start));
        PlaceMusic(step);
    }

    {
        std::unique_lock<std::shared_mutex> l(game::g_poseLock);
        game::g_overrides.swap(next);
    }
    const unsigned player = At<unsigned short>(game::Cent(g_slot), game::kCentNumber);
    for (size_t i = 0; i < own; ++i) {
        const game::Override& o = game::g_overrides[i];
        o.body->AddToScene(o.origin, o.yaw, i == 0 ? player : o.body == g_props ? 0x7fe : 0x7ff); // the world's slot, which no object uses, and the hidden viewmodel's
    }
    std::lock_guard<std::mutex> l(g_shared);
    g_statusEmote = g_current ? g_current->emote.label : g_partyEmote ? g_partyEmote->emote.label : "";
    g_statusDancers = static_cast<int>(g_guests.size());
}

// ---- Hooks -----------------------------------------------------------------------------------------------------------

inline void Hook_AddPlayers(int localClient, char pip)
{
    game::o_AddPlayers(localClient, pip);
    if (localClient == 0 && pip == 0) Tick();
}

inline void Hook_AddViewmodel(void* obj, void* cent, unsigned num, unsigned flags, const float* light, float a, int b)
{
    if (!g_current) game::o_AddViewmodel(obj, cent, num, flags, light, a, b);
}

inline void Hook_CalcView(int localClient)
{
    game::o_CalcView(localClient);
    if (!g_current || localClient != 0) return;
    float* view = game::g_viewOrigin; // followed by the forward, left and up axes
    const V3 origin = PlayerOrigin();
    const float pivot[3] = { origin.x, origin.y, origin.z + 52.0f };
    const float back[3] = { -view[3], -view[4], -view[5] };
    const float e = std::min(1.0f, static_cast<float>((g_now - g_camSince) / 0.25));
    float distance = Get(CamDistance) * (0.4f + 0.6f * e * (2.0f - e));
    MW3NCP_MapHit hit;
    if (g_core->GetMapState() == 2 && g_core->RaycastMap(pivot, back, distance + 8.0f, &hit))
        distance = std::max(12.0f, std::min(distance, hit.distance - 8.0f));
    for (int i = 0; i < 3; ++i) view[i] = pivot[i] + back[i] * distance;
    if (Get(BeamEffect) && beam::IsBeam(g_current->emote.id)) beam::Shake(view);
}

// Whether the server should leave this entity alone this frame.
inline bool Held(const game::u8* ent)
{
    const unsigned number = At<unsigned short>(ent, game::kEntNumber);
    if (number >= game::kMaxEntities) return false;
    std::atomic<int>& hold = g_hold[number];
    const int state = hold;
    if (state == kNotHeld) return false;
    int expected = -1;
    const int uses = At<int>(ent, game::kEntUses);
    if (!g_holdUses[number].compare_exchange_strong(expected, uses) && expected != uses) {
        hold = kNotHeld; // somebody new in this slot
        return false;
    }
    if (state == kLeft) return false;
    if (RealTime() - g_lastTick > 1.0 || !At<void*>(ent, game::kEntActor)) return false; // no frames: the party is gone
    const int health = At<int>(ent, game::kEntHealth);
    expected = state;
    if (health <= 0 || At<void*>(ent, game::kEntLink) || (state == kHeld && health < g_holdHealth[number])) {
        hold.compare_exchange_strong(expected, kLeft);
        return false;
    }
    if (state == kHeld) return true;
    // Let a jump or a climb finish first.
    if (At<unsigned short>(ent, game::kEntGround) == 0x7ff && RealTime() - g_holdSince[number] < 1.2) return false;
    g_holdHealth[number] = health;
    g_holdEnt[number] = ent;
    return hold.compare_exchange_strong(expected, kHeld);
}
inline void SeeEntity(game::u8* ent)
{
    const unsigned number = At<unsigned short>(ent, game::kEntNumber);
    if (!game::g_entities && number < game::kMaxEntities) game::g_entities = ent - number * static_cast<size_t>(game::kEntStride);
}
inline void Hook_Think(game::u8* ent) { SeeEntity(ent); beam::OnServerEntity(g_slot); if (!Held(ent)) game::o_Think(ent); }
inline void Hook_AnimTime(game::u8* ent, float seconds) { if (!Held(ent)) game::o_AnimTime(ent, seconds); }
inline int Hook_AnimMarks(game::u8* ent, int notify) { return Held(ent) ? 0 : game::o_AnimMarks(ent, notify); }

// The engine's movement step, run by the server and again by the client's prediction: both must see the same input.
inline void OnPmove(int phase, unsigned long long pmovePtr)
{
    if (phase != 0) return;
    game::u8* pm = reinterpret_cast<game::u8*>(pmovePtr);
    struct { game::u8* ps; int time, buttons; } head = {};
    signed char move[2] = {};
    V3 at;
    if (!g_api->ReadMemory(pm, &head, sizeof(head)) || !g_api->ReadMemory(pm + 0x24, move, 2) || !head.ps ||
        !g_api->ReadMemory(head.ps + game::kPsOrigin, &at, sizeof(at))) return;
    // The host also moves its co-op partner, who is held as their own messages say.
    bool partner = false;
    if (head.ps != game::g_ps) {
        game::u8* client[2] = {};
        game::u8* const all = game::g_entities;
        for (int i = 0; all && i < 2; ++i) g_api->ReadMemory(all + i * game::kEntStride + game::kEntClient, &client[i], sizeof(client[i]));
        if (head.ps == client[1] && g_slot == 0) partner = true;
        else if (head.ps != client[0] && vip::len(at - PlayerOrigin()) > 64.0f) return;
    }
    if (partner) {
        const int control = g_partnerControl;
        if (control == kFree || RealTime() - g_partnerHeard > 1.5) return;
        const int none = 0;
        const signed char held[2] = { static_cast<signed char>(control == kWalk ? g_partnerForward.load() : 0),
                                      static_cast<signed char>(control == kWalk ? g_partnerRight.load() : 0) };
        g_api->WriteMemory(pm + 0x0C, &none, sizeof(none));
        g_api->WriteMemory(pm + 0x24, held, 2);
        return;
    }
    static std::atomic<int> newest{0};
    const int seen = newest;
    if (head.time >= seen || seen - head.time > 2000) { // prediction replays older commands too
        newest = head.time;
        g_rawForward = move[0];
        g_rawRight = move[1];
        g_rawButtons = head.buttons;
    }
    const int control = g_control;
    if (control == kFree || RealTime() - g_lastTick > 1.0) return;
    const int none = 0;
    const signed char held[2] = { static_cast<signed char>(control == kWalk ? g_walkForward.load() : 0),
                                  static_cast<signed char>(control == kWalk ? g_walkRight.load() : 0) };
    g_api->WriteMemory(pm + 0x0C, &none, sizeof(none));
    g_api->WriteMemory(pm + 0x24, held, 2);
}

} // namespace emote
