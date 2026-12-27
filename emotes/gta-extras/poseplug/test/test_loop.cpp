// Loop points of imported emotes (loop_fix.hpp), on a made-up dance: 60 frames of lead-in, then a loop of 140.
// Like the imports it is stored twice in a row, and its song is cut in two where the copy starts.
//   cl /nologo /std:c++20 /EHsc /O2 /W4 /WX /D_CRT_SECURE_NO_WARNINGS test_loop.cpp && test_loop.exe
#include "../src/loop_fix.hpp"

#include <cstdio>
#include <random>

namespace {
constexpr int kLead = 60, kLoop = 140, kAll = kLead + kLoop;
int failed = 0;

void check(bool ok, const char* what)
{
    std::printf("%s: %s\n", what, ok ? "PASS" : "FAIL");
    failed += !ok;
}

// How far bone `i` is turned: round and round with the loop, and the lead-in comes into that from somewhere else.
float turn(int frame, int i)
{
    return 0.8f * std::sin(6.2831853f * (frame - kLead) / kLoop + 1.6f * i) + 1.5f * std::fmax(0.0f, 1 - frame / 50.0f);
}

vip::Clip dance(bool twice)
{
    vip::Clip c;
    c.version = 3;
    c.entries.resize(3);
    c.frames = twice ? 2 * kAll : kAll;
    c.loop_start = twice ? kAll : kLead;
    for (uint32_t f = 0; f < c.frames; ++f) {
        for (int k = 0; k < 3; ++k)
            c.data.push_back(0);
        for (int i = 0; i < 3; ++i) {
            const float a = turn(static_cast<int>(f) % kAll, i) / 2;
            for (const float v : {std::sin(a), 0.0f, 0.0f, std::cos(a)})
                c.data.push_back(v);
        }
    }
    c.close_loop();
    return c;
}

float gap(const vip::Clip& a, float ta, const vip::Clip& b, float tb)
{
    vip::V3 o;
    std::vector<vip::Q> p, q;
    a.sample(ta, o, p);
    b.sample(tb, o, q);
    float most = 0;
    for (size_t i = 0; i < p.size(); ++i)
        most = std::fmax(most, 1 - std::fabs(vip::qdot(p[i], q[i])));
    return most;
}
} // namespace

int main()
{
    const vip::Clip truth = dance(false);

    vip::Clip right = truth;
    check(!loopfix::FixClip(right).found && !right.skip && right.loop_start == truth.loop_start, "a clip that loops right stays as it is");

    vip::Clip c = dance(true);
    loopfix::Music m;
    m.hasIntro = m.hasLoop = true;
    auto& f = m.loop.format;
    f.wFormatTag = WAVE_FORMAT_PCM;
    f.nChannels = 1;
    f.wBitsPerSample = 16;
    f.nBlockAlign = 2;
    f.nSamplesPerSec = 24000;
    m.intro.format = f;
    const size_t lead = kLead * 800, loop = kLoop * 800, half = kAll * 800; // 24000 / 30 samples per frame
    std::mt19937 noise(1);
    std::vector<int16_t> song(2 * half);
    for (size_t i = 0; i < song.size(); ++i)
        song[i] = i >= lead + loop ? song[i - loop] : static_cast<int16_t>(static_cast<int>(noise() % 20000) - 10000);
    const auto* bytes = reinterpret_cast<const uint8_t*>(song.data());
    m.intro.pcm.assign(bytes, bytes + half * 2);
    m.loop.pcm.assign(bytes + half * 2, bytes + half * 4);
    const float speed = loopfix::Match(m, c);

    check(c.frames == 2 * kAll && c.skip == kAll && c.loop_start == kAll + kLead, "the copy is passed over and the loop starts after the lead-in");
    float most = 0;
    for (float t = 0; t < 20; t += 0.0137f)
        most = std::fmax(most, gap(c, t, truth, t));
    check(most < 1e-3f, "it plays like the dance did before it was stored twice");
    check(!m.hasIntro && m.loop.length == loop && std::fabs(speed - 1) < 1e-4f, "the song is whole again and repeats with the dance");
    const auto* out = reinterpret_cast<const int16_t*>(m.loop.pcm.data());
    check(m.loop.begin >= 8 && std::equal(out + m.loop.begin - 8, out + m.loop.begin, out + m.loop.begin + m.loop.length - 8), "without a break in the sound");

    // Many copies end in the very first pose of the dance, which looks as if it loops there.
    vip::Clip odd = dance(true);
    const std::vector<float> pose(odd.data.begin(), odd.data.begin() + static_cast<ptrdiff_t>(odd.stride()));
    odd.data.insert(odd.data.end(), pose.begin(), pose.end());
    ++odd.frames;
    odd.close_loop();
    const loopfix::Dance d = loopfix::FixClip(odd);
    check(d.found && d.loose && std::fabs(d.length * odd.fps - kLoop) < 1.5 && std::fabs(d.start * odd.fps - kLead) < 1.5, "a copy that ends in the dance's first pose is seen through");

    std::printf("%s\n", failed ? "FAILED" : "ALL PASS");
    return failed != 0;
}
