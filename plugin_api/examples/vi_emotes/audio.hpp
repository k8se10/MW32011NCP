// Emote music (an intro, then a loop with no gap) and the wheel's sounds, through XAudio2.
#pragma once
#define XAUDIO2_HELPER_FUNCTIONS
#include <xaudio2.h>
#include <xaudio2fx.h>
#include <x3daudio.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include "media.hpp"

namespace audio {

struct Wave {
    std::vector<char> file;
    WAVEFORMATEX format = {};
    const BYTE* data = nullptr;
    UINT32 size = 0;

    bool Load(const std::wstring& path)
    {
        if (!media::ReadFileTo(path, file) || file.size() < 44 || memcmp(file.data(), "RIFF", 4) || memcmp(file.data() + 8, "WAVE", 4)) return false;
        for (size_t p = 12; p + 8 <= file.size();) {
            UINT32 n;
            memcpy(&n, &file[p + 4], 4);
            const size_t room = file.size() - p - 8;
            if (!memcmp(&file[p], "fmt ", 4) && n >= 16 && n <= room) memcpy(&format, &file[p + 8], 16);
            if (!memcmp(&file[p], "data", 4)) {
                data = reinterpret_cast<const BYTE*>(&file[p + 8]);
                size = n < room ? n : static_cast<UINT32>(room);
                break;
            }
            p += 8 + static_cast<size_t>(n) + (n & 1);
        }
        if (!data || format.wFormatTag != WAVE_FORMAT_PCM || !format.nBlockAlign) return false;
        size -= size % format.nBlockAlign;
        return size > 0;
    }
    float Seconds() const { return format.nSamplesPerSec ? static_cast<float>(size / format.nBlockAlign) / format.nSamplesPerSec : 0; }
    // What repeats, in sample frames; 0 = the whole file.
    UINT32 loopBegin = 0, loopLength = 0;

    // Makes the music repeat in step with the dance, whose loop lasts `dance` seconds. Most files already last a whole
    // number of dance loops, silence at their end included, so that silence is part of the timing and stays. Files that
    // miss by a little are cut or padded to it, with a ringing end mixed over the start of the next repeat. Songs whose
    // length has nothing to do with the dance keep their own; trimEdges then skips their silent ends on repeats.
    void FitLoop(double dance, bool trimEdges)
    {
        loopBegin = loopLength = 0;
        if (format.wBitsPerSample != 16 || !format.nSamplesPerSec || !format.nChannels || format.nBlockAlign != format.nChannels * 2) return;
        const short* s = reinterpret_cast<const short*>(data);
        const UINT32 step = format.nChannels, frames = size / format.nBlockAlign, rate = format.nSamplesPerSec;
        int peak = 0;
        for (UINT32 i = 0; i < frames * step; ++i) peak = std::max(peak, abs(static_cast<int>(s[i])));
        const int threshold = std::max(1, std::min(16, peak / 1024));
        const auto heard = [&](UINT32 f) { for (UINT32 c = 0; c < step; ++c) if (abs(s[f * step + c]) > threshold) return true; return false; };
        UINT32 first = 0, end = frames;
        while (first < end && !heard(first)) ++first;
        while (end > first && !heard(end - 1)) --end;
        if (first == end) return;

        const double period = Period(dance, static_cast<double>(frames) / rate, static_cast<double>(end) / rate);
        if (period > 0) { Rebuild(static_cast<UINT32>(period * rate + 0.5), end); return; }
        if (!trimEdges) return;
        // A gap counts from 10 ms, and 2 ms of it is kept: the rule of the Fortnite collection's own player.
        const UINT32 minimum = std::max<UINT32>(1, rate / 100), guard = std::max<UINT32>(1, rate / 500);
        const UINT32 begin = first >= minimum ? (first > guard ? first - guard : 0) : 0;
        end = frames - end >= minimum ? std::min(frames, end + guard) : frames;
        if (begin == 0 && end == frames) return;
        loopBegin = begin;
        loopLength = end - begin;
    }
    // The length in seconds the music should repeat at, or 0 for its own. full: the file's, sound: up to its last sound.
    static double Period(double dance, double full, double sound)
    {
        if (dance < 0.1) return 0;
        const double nearest = dance * std::max(1.0, std::floor(full / dance + 0.5));
        if (std::fabs(nearest - full) <= 0.06) return nearest;
        const double enough = dance * std::max(1.0, std::ceil((sound - 0.15) / dance));
        if (enough <= full + 0.2 || sound <= dance) return enough;
        return sound <= dance + 1.0 ? dance : 0;
    }

private:
    std::vector<short> fitted_;
    void Rebuild(UINT32 period, UINT32 end)
    {
        const UINT32 step = format.nChannels, frames = size / format.nBlockAlign;
        const short* s = reinterpret_cast<const short*>(data);
        // Without an end to mix in, one pass repeats. With one, the first pass starts clean and the second repeats.
        const UINT32 over = end > period ? std::min(end - period, period) : 0;
        fitted_.assign(static_cast<size_t>(period) * step * (over ? 2 : 1), 0);
        for (int pass = 0; pass < (over ? 2 : 1); ++pass)
            memcpy(&fitted_[static_cast<size_t>(period) * step * pass], s, static_cast<size_t>(std::min(period, frames)) * format.nBlockAlign);
        for (UINT32 i = 0; i < over * step; ++i) {
            short& to = fitted_[static_cast<size_t>(period) * step + i];
            to = static_cast<short>(std::max(-32768, std::min(32767, to + s[static_cast<size_t>(period) * step + i])));
        }
        data = reinterpret_cast<const BYTE*>(fitted_.data());
        size = static_cast<UINT32>(fitted_.size() * 2);
        loopBegin = over ? period : 0;
        loopLength = period;
        file = std::vector<char>();
    }
};

struct Music {
    Wave intro, loop;
    bool hasIntro = false, hasLoop = false;
};

constexpr int kMaxSpeakers = 8;
struct Placement { // how the music reaches the listener, apart from its volume
    float speakers[kMaxSpeakers] = {}; // of a sound at a point, see Player::Aim
    float spread = 1;                  // 1 = plain stereo, 0 = only the point
    float open = 1;                    // 0 = fully muffled by walls
    float echo = 0, decay = 1;         // the listener's room: reverb level and seconds
};

class Player {
public:
    bool Init()
    {
        if (engine_) return true;
        if (failed_) return false;
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (FAILED(XAudio2Create(&engine_)) || FAILED(engine_->CreateMasteringVoice(&master_, XAUDIO2_DEFAULT_CHANNELS, kRate))) { engine_ = nullptr; failed_ = true; }
        if (!engine_) return false;
        XAUDIO2_VOICE_DETAILS d;
        master_->GetVoiceDetails(&d);
        DWORD mask = 0;
        speakers_ = d.InputChannels;
        placed_ = speakers_ >= 2 && speakers_ <= kMaxSpeakers && SUCCEEDED(master_->GetChannelMask(&mask)) && mask &&
                  SUCCEEDED(X3DAudioInitialize(mask, X3DAUDIO_SPEED_OF_SOUND, x3d_));
        IUnknown* effect = nullptr;
        if (placed_ && SUCCEEDED(XAudio2CreateReverb(&effect))) {
            XAUDIO2_EFFECT_DESCRIPTOR e = { effect, TRUE, 2 };
            const XAUDIO2_EFFECT_CHAIN chain = { 1, &e };
            if (FAILED(engine_->CreateSubmixVoice(&echo_, 2, kRate, 0, 0, nullptr, &chain))) echo_ = nullptr;
            effect->Release();
        }
        return engine_ != nullptr;
    }
    // at: seconds into the emote, for joining one that is already going
    void Play(std::shared_ptr<Music> m, float volume, double at = 0)
    {
        Stop();
        if (!m || (!m->hasIntro && !m->hasLoop) || !Init()) return;
        const auto samples = [](const Wave& w) { return w.size / w.format.nBlockAlign; };
        UINT32 skip = static_cast<UINT32>(std::max(0.0, at) * (m->hasIntro ? m->intro : m->loop).format.nSamplesPerSec);
        const bool intro = m->hasIntro && skip < samples(m->intro);
        if (!intro && !m->hasLoop) return; // over already
        if (!intro && m->hasIntro) skip -= samples(m->intro);
        if (!intro && !m->loop.loopLength) skip %= samples(m->loop); // else Submit wraps it
        const Wave& first = intro ? m->intro : m->loop;
        XAUDIO2_SEND_DESCRIPTOR to[2] = { { 0, master_ }, { 0, echo_ } };
        const XAUDIO2_VOICE_SENDS sends = { echo_ ? 2u : 1u, to };
        if (FAILED(engine_->CreateSourceVoice(&voice_, &first.format, XAUDIO2_VOICE_USEFILTER, 2.0f, nullptr, &sends))) { voice_ = nullptr; return; }
        channels_ = first.format.nChannels;
        if (channels_ <= 2 && speakers_ <= kMaxSpeakers) {
            voice_->GetOutputMatrix(master_, channels_, speakers_, stereo_);
            memcpy(matrix_, stereo_, sizeof(matrix_));
        }
        open_ = 1;
        level_ = 0;
        Echo();
        music_ = m;
        if (intro) Submit(voice_, m->intro, false, skip);
        // A loop in another sample format cannot follow on the same voice; in the releases both parts of an emote always match.
        if (m->hasLoop && (!intro || !memcmp(&m->intro.format, &m->loop.format, 16))) Submit(voice_, m->loop, true, intro ? 0 : skip);
        voice_->SetVolume(volume);
        voice_->Start();
        paused_ = false;
    }
    void Stop()
    {
        if (voice_) voice_->DestroyVoice(); // returns once XAudio2 no longer reads the buffers
        voice_ = nullptr;
        music_.reset();
    }
    void Pause(bool on)
    {
        if (!voice_ || on == paused_) return;
        paused_ = on;
        if (on) voice_->Stop(); else voice_->Start();
    }
    void Volume(float v) { if (voice_) voice_->SetVolume(v); }
    // Speaker levels for a sound in a direction: metres to the right, up and ahead of the listener.
    bool Aim(float right, float up, float ahead, float* out)
    {
        if (!Init() || !placed_) return false;
        X3DAUDIO_LISTENER ear = {};
        ear.OrientFront = { 0, 0, 1 };
        ear.OrientTop = { 0, 1, 0 };
        X3DAUDIO_DISTANCE_CURVE_POINT points[2] = { { 0, 1 }, { 1, 1 } }; // direction only: the caller owns the distance
        X3DAUDIO_DISTANCE_CURVE flat = { points, 2 };
        X3DAUDIO_EMITTER from = {};
        from.OrientFront = { 0, 0, 1 };
        from.OrientTop = { 0, 1, 0 };
        from.Position = { right, up, ahead };
        from.ChannelCount = 1;
        from.CurveDistanceScaler = 1;
        from.InnerRadius = 2;
        from.InnerRadiusAngle = X3DAUDIO_PI / 4;
        from.pVolumeCurve = &flat;
        X3DAUDIO_DSP_SETTINGS dsp = {};
        dsp.SrcChannelCount = 1;
        dsp.DstChannelCount = speakers_;
        dsp.pMatrixCoefficients = out;
        X3DAudioCalculate(x3d_, &ear, &from, X3DAUDIO_CALCULATE_MATRIX, &dsp);
        return true;
    }
    // Moves the sound towards the placement, smoothly. False when XAudio2 refused something.
    bool Place(const Placement& p, float seconds)
    {
        if (!voice_ || !placed_ || channels_ > 2) return true;
        const float k = std::min(1.0f, seconds * 8.0f);
        const float share = channels_ == 2 ? 0.7f : 1.0f; // both of the music's channels meet at the point
        for (UINT32 s = 0; s < speakers_; ++s)
            for (UINT32 c = 0; c < channels_; ++c) {
                float& m = matrix_[s * channels_ + c];
                m += (stereo_[s * channels_ + c] * p.spread + p.speakers[s] * share * (1 - p.spread) - m) * k;
            }
        open_ += (p.open - open_) * k;
        level_ += (p.echo - level_) * k;
        bool ok = SUCCEEDED(voice_->SetOutputMatrix(master_, channels_, speakers_, matrix_));
        XAUDIO2_FILTER_PARAMETERS f = { LowPassOnePoleFilter, 1.0f, 1.0f };
        if (open_ < 0.98f) f.Frequency = XAudio2CutoffFrequencyToOnePoleCoefficient(700.0f * powf(28.0f, open_), kRate);
        ok = SUCCEEDED(voice_->SetFilterParameters(&f)) && ok;
        if (echo_ && fabsf(p.decay - decay_) > 0.15f * decay_) {
            XAUDIO2FX_REVERB_I3DL2_PARAMETERS room = XAUDIO2FX_I3DL2_PRESET_ROOM;
            room.DecayTime = decay_ = p.decay;
            XAUDIO2FX_REVERB_PARAMETERS native;
            ReverbConvertI3DL2ToNative(&room, &native);
            ok = SUCCEEDED(echo_->SetEffectParameters(0, &native, sizeof(native))) && ok;
        }
        return Echo() && ok;
    }
    void Sound(const wchar_t* name, float volume)
    {
        if (!Init()) return;
        Effect* e = nullptr;
        for (auto& x : effects_) if (x->name == name) e = x.get();
        if (!e) {
            effects_.push_back(std::make_unique<Effect>());
            e = effects_.back().get();
            e->name = name;
            if (e->wave.Load(media::Data() + L"\\ui\\" + name) && FAILED(engine_->CreateSourceVoice(&e->voice, &e->wave.format))) e->voice = nullptr;
        }
        if (!e->voice) return;
        e->voice->Stop();
        e->voice->FlushSourceBuffers();
        Submit(e->voice, e->wave, false);
        e->voice->SetVolume(volume);
        e->voice->Start();
    }

private:
    static constexpr UINT32 kRate = 48000; // one rate for all voices, and one the reverb takes
    bool Echo()
    {
        if (!echo_ || channels_ > 2) return true;
        const float two[4] = { level_, 0, 0, level_ }, one[2] = { level_, level_ };
        return SUCCEEDED(voice_->SetOutputMatrix(echo_, channels_, 2, channels_ == 2 ? two : one));
    }
    struct Effect {
        std::wstring name;
        Wave wave;
        IXAudio2SourceVoice* voice = nullptr;
    };
    static void Submit(IXAudio2SourceVoice* v, const Wave& w, bool forever, UINT32 from = 0)
    {
        XAUDIO2_BUFFER b = {};
        b.AudioBytes = w.size;
        b.pAudioData = w.data;
        b.LoopCount = forever ? XAUDIO2_LOOP_INFINITE : 0;
        if (forever && w.loopLength) {
            b.LoopBegin = w.loopBegin;
            b.LoopLength = w.loopLength;
            // A late start joins the repeat it would be in by now.
            if (from >= w.loopBegin + w.loopLength) from = w.loopBegin + (from - w.loopBegin) % w.loopLength;
        }
        b.PlayBegin = from;
        if (forever || !v) b.Flags = XAUDIO2_END_OF_STREAM;
        v->SubmitSourceBuffer(&b);
    }
    IXAudio2* engine_ = nullptr;
    IXAudio2MasteringVoice* master_ = nullptr;
    IXAudio2SourceVoice* voice_ = nullptr;
    IXAudio2SubmixVoice* echo_ = nullptr;
    X3DAUDIO_HANDLE x3d_ = {};
    UINT32 speakers_ = 0, channels_ = 0;
    bool placed_ = false;
    float stereo_[2 * kMaxSpeakers] = {}, matrix_[2 * kMaxSpeakers] = {}, open_ = 1, level_ = 0, decay_ = 0.01f;
    std::shared_ptr<Music> music_;
    std::vector<std::unique_ptr<Effect>> effects_;
    bool paused_ = false, failed_ = false;
};

} // namespace audio
