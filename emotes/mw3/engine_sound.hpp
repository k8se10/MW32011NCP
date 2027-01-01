// Emote music through the game's own sound engine: its volume settings, its pause, its place in the level and its echo. The engine opens the voice for a sound entry of ours; an
// intro and a loop without a gap are then put on that very voice. Where the engine is not as expected, the emotes' own player (audio.hpp) takes over.
// How the engine plays: NCP's re_notes/x64_migration/sound_engine_x64.md. Everything here runs on the game's main thread.
#pragma once
#include <deque>
#include <memory>
#include "audio.hpp"
#include "game.hpp"

namespace esound {

using game::u8; using game::At; using game::Put;
typedef unsigned (*Play_t)(void* alias, void* same, float blend, float volume, float pitch, unsigned entity, const float* origin, int* voice, int zero, char no, float one, int yes, int depth);
typedef void (*Stop_t)(int voice);
inline Play_t g_play; inline Stop_t g_stop; inline u8 *g_base, *g_channels; inline int g_voicesAt, g_entriesAt; inline int g_ready = -1; // -1 not looked yet, 0 no, 1 yes

constexpr int kEntry = 0x130, kAlias = 0x98, kChannel = 0x54, kEntryAlias = 0xC8, kEntryVolume = 0x94, kEntryWaits = 0x14, kEntryRank = 0x120, kEntryHushed = 0x124, kVoices = 0x40, kStreamed = 0x2E; constexpr unsigned kAssetSound = 11, kAssetCurve = 12, kNobody = 0x7FF;
// The engine ranks its sounds: while one of a higher rank runs, all below it are faded out within a moment (S_Update's look at the ranks, 0x14027ad90, and the volume, 0x14026fb00). The music stood at the
// bottom, like the click of a mouse whose entry it is made after: in a level with radio, music or a helicopter it was gone at once. So it takes the highest rank that is running without it. Equal ranks leave
// each other alone, so nothing is turned down for it either.
template <class Live, class Rank> unsigned char Highest(int without, Live live, Rank rank) { unsigned char most = 0; for (int i = 0; i < kVoices; ++i) if (i != without && live(i) && rank(i) > most) most = rank(i); return most; }
struct Piece { u8 alias[kAlias] = {}, file[0x10] = {}, loaded[0x40] = {}; std::shared_ptr<audio::Music> music; }; // what the engine points at while it plays

inline bool Look()
{
    if (g_ready >= 0) return g_ready == 1; g_ready = 0;
    u8* play = game::Scan("sound", "48 8B C4 48 89 58 08 48 89 70 18 48 89 78 20 48 89 50 10 55 41 54 41 55 41 56 41 57 48 8D A8 08 FF FF FF 48 81 EC D0 01 00 00 80 3D ?? ?? ?? ?? 00");
    u8* stop = game::Scan("sound end", "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 40 48 63 D9 8B CB E8 ?? ?? ?? ?? 48 8D 35 ?? ?? ?? ?? 48 8B FB 48 8B 9C DE ?? ?? ?? ?? 48 85 DB 74 ?? 48 69 C7 30 01 00 00 8B 8C 30");
    u8* space = game::Scan("sound channels", "48 63 C1 48 6B C8 54 48 8D 05 ?? ?? ?? ?? 0F B6 04 01 C3");
    if (!play || !stop || !space) return false;
    g_base = game::Rip(stop, 0x19, "\x48\x8D\x35", 3, 7); g_channels = game::Rip(space, 7, "\x48\x8D\x05", 3, 7);
    if (!g_base || g_base != reinterpret_cast<u8*>(GetModuleHandleW(nullptr)) || !g_channels) return false; g_channels -= 0x44;
    g_voicesAt = At<int>(stop, 0x27); g_entriesAt = At<int>(stop, 0x3A) - 0x10; g_play = reinterpret_cast<Play_t>(play); g_stop = reinterpret_cast<Stop_t>(stop); g_ready = 1; return true;
}
inline int Channel(const char* name, bool space) { for (int i = 0; i < 64; ++i) { const u8* c = g_channels + i * kChannel; if (!strncmp(reinterpret_cast<const char*>(c), name, 0x40)) return (c[0x44] != 0) == space ? i : -1; } return -1; }

class Music {
public:
    bool On() const { return piece_ != nullptr; }
    unsigned Entity() const { return entity_; }
    // at: seconds into the emote. entity: who it comes from, or kNobody for plain stereo. False: the engine did not take it
    bool Play(std::shared_ptr<audio::Music> m, float volume, double at, unsigned entity, vip::V3 where, float whole = 157.0f, float gone = 1770.0f) // whole within the one, gone at the other (inches)
    {
        Stop(); if (!m || (!m->hasIntro && !m->hasLoop) || !Look()) return false;
        const bool space = entity != kNobody; const int channel = space ? Channel("norestrict", true) : Channel("norestrict2d", false); u8 *slot = game::FindAsset(kAssetSound, "mouse_click"), *list = slot ? At<u8*>(slot, 8) : nullptr, *like = list ? At<u8*>(list, 8) : nullptr; if (channel < 0 || !like) return false;
        const auto length = [](const audio::Wave& w) { return w.size / w.format.nBlockAlign; }; const bool same = m->hasIntro && m->hasLoop && !memcmp(&m->intro.format, &m->loop.format, 16);
        UINT32 skip = static_cast<UINT32>(std::max(0.0, at) * (m->hasIntro ? m->intro : m->loop).format.nSamplesPerSec); const bool intro = m->hasIntro && skip < length(m->intro); if (!intro && !m->hasLoop) return true; /* over already */ if (!intro && m->hasIntro) skip -= length(m->intro);
        const audio::Wave& first = intro ? m->intro : m->loop; if (first.format.nChannels > 2 || first.format.wBitsPerSample != 16) return false; if (!intro && !m->loop.loopLength) skip %= length(m->loop);

        auto p = std::make_unique<Piece>(); p->music = m; static const char kName[] = "vi_emotes_music";
        Put(p->loaded, 0x00, kName); Put(p->loaded, 0x08, static_cast<unsigned short>(1)); Put(p->loaded, 0x0A, first.format.nChannels); Put(p->loaded, 0x0C, first.format.nSamplesPerSec); Put(p->loaded, 0x10, first.format.nAvgBytesPerSec); Put(p->loaded, 0x14, first.format.nBlockAlign); Put(p->loaded, 0x16, first.format.wBitsPerSample); Put(p->loaded, 0x20, first.size); Put(p->loaded, 0x38, first.data);
        p->file[0] = 1; p->file[1] = 1; Put(p->file, 8, static_cast<void*>(p->loaded));
        u8* a = p->alias; memcpy(a, like, kAlias); Put(a, 0x00, kName); for (int o : { 0x08, 0x10, 0x18 }) Put(a, o, static_cast<void*>(nullptr)); Put(a, 0x28, static_cast<void*>(p->file)); Put(a, 0x34, 1.0f); Put(a, 0x38, 1.0f); Put(a, 0x40, 1.0f); Put(a, 0x44, 1.0f);
        Put(a, 0x48, whole); Put(a, 0x4C, gone); Put(a, 0x50, -1e9f); Put(a, 0x54, 1 | 1 << 7 | channel << 9); Put(a, 0x58, static_cast<unsigned char>(0)); Put(a, 0x5C, 0.0f); Put(a, 0x60, 1.0f); Put(a, 0x70, 0); // (no rank of its own, and what it asks of others is nothing; as it is: whole within 4 metres, gone at 45), no delay
        if (u8* c = game::FindAsset(kAssetCurve, "$default")) if (u8* curve = At<u8*>(c, 8)) Put(a, 0x78, curve);

        const float zero[3] = {}; int voice = -1; g_play(a, a, 0, 1, 1, entity, space ? &where.x : zero, &voice, 0, 0, 1, 1, 0);
        u8* e = voice >= 0 && voice < 0x40 ? Entry(voice) : nullptr; IXAudio2SourceVoice* v = e && At<u8*>(e, kEntryAlias) == a ? Voice(voice) : nullptr; if (!v) { Retire(std::move(p)); return false; }
        v->Stop(); v->FlushSourceBuffers(); if (intro) Submit(v, m->intro, false, skip); if (m->hasLoop && (!intro || same)) Submit(v, m->loop, true, intro ? 0 : skip); // the same voice, with the emote's own beginning and loop on it
        v->Start(); piece_ = std::move(p); voice_ = voice; entity_ = entity; Volume(volume); return true;
    }
    void Volume(float v)
    {
        u8* e = Mine(); if (!e) return; Put(e, kEntryVolume, v); Put(e, kEntryVolume + 4, v); Put(e, kEntryVolume + 8, 0.0f);
        const unsigned char most = Highest(voice_, [](int i) { const u8* o = Entry(i); return (i < kStreamed ? Voice(i) != nullptr : At<int>(o, 0) != 0) && At<int>(o, kEntryWaits) < 0; }, [](int i) { return At<unsigned char>(Entry(i), kEntryRank); });
        Put(e, kEntryRank, most); Put(e, kEntryHushed, 0.0f); static int told = 0; static unsigned char said = 0; if (most > said && told++ < 4) { said = most; char s[120]; sprintf_s(s, "[vi_emotes] the music keeps its volume beside the level's sounds (rank %d)", most); game::g_api->Log(s); }
    }
    void Stop() { if (Mine()) g_stop(voice_); if (piece_) Retire(std::move(piece_)); voice_ = -1; entity_ = kNobody; }
    bool Lost() { return piece_ && !Mine(); } // the engine gave the voice to something else, or a level went
private:
    static u8* Entry(int i) { return g_base + g_entriesAt + static_cast<size_t>(i) * kEntry; }
    static IXAudio2SourceVoice* Voice(int i) { return At<IXAudio2SourceVoice*>(g_base + g_voicesAt, static_cast<size_t>(i) * 8); }
    u8* Mine() { if (!piece_ || voice_ < 0 || !Voice(voice_)) return nullptr; u8* e = Entry(voice_); return At<u8*>(e, kEntryAlias) == piece_->alias ? e : nullptr; }
    void Retire(std::unique_ptr<Piece> p) // the engine may look at an entry for a moment longer
    {
        old_.push_back(std::move(p)); if (old_.size() > 24) old_.pop_front();
    }
    static void Submit(IXAudio2SourceVoice* v, const audio::Wave& w, bool forever, UINT32 from)
    {
        XAUDIO2_BUFFER b = {}; b.AudioBytes = w.size; b.pAudioData = w.data; b.LoopCount = forever ? XAUDIO2_LOOP_INFINITE : 0;
        if (forever && w.loopLength) { b.LoopBegin = w.loopBegin; b.LoopLength = w.loopLength; if (from >= w.loopBegin + w.loopLength) from = w.loopBegin + (from - w.loopBegin) % w.loopLength; }
        b.PlayBegin = from; if (forever) b.Flags = XAUDIO2_END_OF_STREAM; v->SubmitSourceBuffer(&b);
    }
    std::unique_ptr<Piece> piece_; std::deque<std::unique_ptr<Piece>> old_; int voice_ = -1; unsigned entity_ = kNobody;
};

} // namespace esound
