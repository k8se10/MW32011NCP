// Emote music (an intro, then a loop with no gap) and the wheel's sounds, through XAudio2.
#pragma once
#include <xaudio2.h>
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
};

struct Music {
    Wave intro, loop;
    bool hasIntro = false, hasLoop = false;
};

class Player {
public:
    bool Init()
    {
        if (engine_) return true;
        if (failed_) return false;
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (FAILED(XAudio2Create(&engine_)) || FAILED(engine_->CreateMasteringVoice(&master_))) { engine_ = nullptr; failed_ = true; }
        return engine_ != nullptr;
    }
    void Play(std::shared_ptr<Music> m, float volume)
    {
        Stop();
        if (!m || (!m->hasIntro && !m->hasLoop) || !Init()) return;
        const Wave& first = m->hasIntro ? m->intro : m->loop;
        if (FAILED(engine_->CreateSourceVoice(&voice_, &first.format))) { voice_ = nullptr; return; }
        music_ = m;
        if (m->hasIntro) Submit(voice_, m->intro, false);
        // A loop in another sample format cannot follow on the same voice; in the releases both parts of an emote always match.
        if (m->hasLoop && (!m->hasIntro || !memcmp(&m->intro.format, &m->loop.format, 16))) Submit(voice_, m->loop, true);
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
    struct Effect {
        std::wstring name;
        Wave wave;
        IXAudio2SourceVoice* voice = nullptr;
    };
    static void Submit(IXAudio2SourceVoice* v, const Wave& w, bool forever)
    {
        XAUDIO2_BUFFER b = {};
        b.AudioBytes = w.size;
        b.pAudioData = w.data;
        b.LoopCount = forever ? XAUDIO2_LOOP_INFINITE : 0;
        if (forever || !v) b.Flags = XAUDIO2_END_OF_STREAM;
        v->SubmitSourceBuffer(&b);
    }
    IXAudio2* engine_ = nullptr;
    IXAudio2MasteringVoice* master_ = nullptr;
    IXAudio2SourceVoice* voice_ = nullptr;
    std::shared_ptr<Music> music_;
    std::vector<std::unique_ptr<Effect>> effects_;
    bool paused_ = false, failed_ = false;
};

} // namespace audio
