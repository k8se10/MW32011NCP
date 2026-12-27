#include "../src/music_core.hpp"
#include <cstdio>
#include <vector>
#include <cstring>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <xaudio2.h>
#include <objbase.h>
#pragma comment(lib, "ole32.lib")
#endif
using namespace vip;
#ifdef _WIN32
static int device_test() {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    HMODULE dll = LoadLibraryW(L"xaudio2_9.dll");
    if (!dll) dll = LoadLibraryW(L"xaudio2_8.dll");
    if (!dll) return 1;
    using CreateFn = HRESULT(WINAPI*)(IXAudio2**, UINT32, XAUDIO2_PROCESSOR);
    auto create = reinterpret_cast<CreateFn>(GetProcAddress(dll, "XAudio2Create"));
    IXAudio2* engine = nullptr; IXAudio2MasteringVoice* master = nullptr; IXAudio2SourceVoice* voice = nullptr;
    bool ok = create && SUCCEEDED(create(&engine, 0, XAUDIO2_DEFAULT_PROCESSOR));
    if (ok) ok = SUCCEEDED(engine->CreateMasteringVoice(&master));
    WAVEFORMATEX format{}; format.wFormatTag = WAVE_FORMAT_PCM; format.nChannels = 1;
    format.nSamplesPerSec = 24000; format.wBitsPerSample = 16;
    format.nBlockAlign = 2; format.nAvgBytesPerSec = 48000;
    if (ok) ok = SUCCEEDED(engine->CreateSourceVoice(&voice, &format));
    std::vector<int16_t> pcm(4800), intro(1200);
    for (int i = 1200; i < 3600; ++i) pcm[i] = 100;
    const auto region = pcm16_loop_region(pcm.data(), pcm.size(), 1, format.nSamplesPerSec);
    XAUDIO2_BUFFER first{}, loop{};
    first.AudioBytes = static_cast<UINT32>(intro.size() * 2);
    first.pAudioData = reinterpret_cast<const BYTE*>(intro.data());
    loop.AudioBytes = static_cast<UINT32>(pcm.size() * 2);
    loop.pAudioData = reinterpret_cast<const BYTE*>(pcm.data());
    loop.LoopCount = XAUDIO2_LOOP_INFINITE; loop.LoopBegin = region.begin; loop.LoopLength = region.length;
    if (ok) {
        voice->SetVolume(0); // Verify the actual device without playing a test tone.
        ok = SUCCEEDED(voice->SubmitSourceBuffer(&first)) && SUCCEEDED(voice->SubmitSourceBuffer(&loop)) &&
             SUCCEEDED(voice->Start(0));
    }
    XAUDIO2_VOICE_STATE running{}, paused{}, held{}, resumed{};
    if (ok) {
        Sleep(700); voice->GetState(&running);
        ok = running.BuffersQueued == 1 && running.SamplesPlayed > pcm.size() * 2;
        voice->Stop(0); Sleep(50); voice->GetState(&paused);
        Sleep(100); voice->GetState(&held);
        ok = ok && held.SamplesPlayed == paused.SamplesPlayed;
        voice->Start(0); Sleep(150); voice->GetState(&resumed);
        ok = ok && resumed.SamplesPlayed > held.SamplesPlayed && resumed.BuffersQueued == 1;
    }
    if (voice) voice->DestroyVoice();
    if (!ok) std::printf("device diagnostic: engine=%d master=%d voice=%d queued=%u played=%llu paused=%llu held=%llu resumed=%llu\n",
        engine != nullptr, master != nullptr, voice != nullptr, running.BuffersQueued,
        static_cast<unsigned long long>(running.SamplesPlayed), static_cast<unsigned long long>(paused.SamplesPlayed),
        static_cast<unsigned long long>(held.SamplesPlayed), static_cast<unsigned long long>(resumed.SamplesPlayed));
    if (master) master->DestroyVoice();
    if (engine) engine->Release();
    FreeLibrary(dll);
    if (SUCCEEDED(com)) CoUninitialize();
    std::printf("XAudio2 intro -> trimmed infinite loop, pause/resume (muted): %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
#endif
int main(int argc, char** argv) {
    int failed = 0;
    auto check = [&](const char* label, const std::vector<int16_t>& pcm, uint16_t channels,
                     uint32_t begin, uint32_t length) {
        const auto region = pcm16_loop_region(pcm.data(), pcm.size() / channels, channels, 1000);
        const bool ok = region.begin == begin && region.length == length;
        std::printf("%s: begin %u, length %u: %s\n", label, region.begin, region.length, ok ? "PASS" : "FAIL");
        failed += !ok;
    };
    std::vector<int16_t> mono(100);
    for (int i = 20; i < 60; ++i) mono[i] = 2000;
    check("silent padding stays outside repeated region", mono, 1, 18, 44);
    std::vector<int16_t> stereo(200);
    for (int i = 20; i < 30; ++i) stereo[i * 2] = 2000;
    for (int i = 40; i < 70; ++i) stereo[i * 2 + 1] = 2000;
    check("all channels contribute to audible bounds", stereo, 2, 18, 54);
    check("complete music cycle stays intact", std::vector<int16_t>(100, 2000), 1, 0, 0);
    check("silent file is safe", std::vector<int16_t>(100), 1, 0, 0);
    check("quiet music is retained", std::vector<int16_t>(100, 8), 1, 0, 0);
    check("short pauses are retained", {0, 2000, 2000, 0}, 1, 0, 0);
#ifdef _WIN32
    if (argc > 1 && std::strcmp(argv[1], "--device") == 0) failed += device_test();
#else
    (void)argc; (void)argv;
#endif
    return failed ? 1 : 0;
}
