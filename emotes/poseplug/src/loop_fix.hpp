// The true loop of the extra emotes. The collection's converter did not know where the Fortnite emotes repeat: it wrote
// most clips twice in a row ("intro" and "loop" are the same frames, start of the dance included) and cut one continuous
// song at that length into intro.wav and loop.wav. Played as they are, the dance snaps back to its very start and the song
// restarts in the middle. But a dance that loops ends in the pose its loop starts with, so the point can be found again,
// and with it the stretch of the song that repeats. Emotes that are not imports (no "fn_") are right and never come here.
#pragma once
#include "pose_core.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmreg.h>

namespace loopfix {

struct Wave {
    WAVEFORMATEX format{};
    std::vector<uint8_t> pcm;
    uint32_t begin = 0, length = 0; // what repeats, in sample frames; 0 = all of it
    [[nodiscard]] double Seconds() const { return static_cast<double>(pcm.size()) / format.nBlockAlign / format.nSamplesPerSec; }
};
struct Music {
    Wave intro, loop;
    bool hasIntro = false, hasLoop = false;
};

struct Dance {
    bool found = false, doubled = false;
    double start = 0, length = 0; // seconds: where the loop starts and how long it lasts
    bool loose = false;           // the last frame was missing: the length is good to two frames, not one
};

// Mean angle between two frames, in degrees.
inline float Apart(const vip::Clip& c, size_t a, size_t b)
{
    const float* p = &c.data[a * c.stride() + 3];
    const float* q = &c.data[b * c.stride() + 3];
    float sum = 0;
    for (size_t i = 0; i < c.entries.size(); ++i, p += 4, q += 4) {
        const float l = std::sqrt((p[0] * p[0] + p[1] * p[1] + p[2] * p[2] + p[3] * p[3]) * (q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]));
        if (l > 1e-9f) sum += 2 * std::acos(std::fmin(1.0f, std::fabs(p[0] * q[0] + p[1] * q[1] + p[2] * q[2] + p[3] * q[3]) / l));
    }
    return sum * 57.29578f / c.entries.size();
}

inline Dance FixClip(vip::Clip& c)
{
    Dance out;
    uint32_t ls = c.loop_start, n = c.frames - ls;
    if (!c.loop || n < 20 || c.entries.empty()) return out;
    // A pose held still at the end of a moving dance is filling, and so is the frame it holds.
    const auto held = [&c](uint32_t from, uint32_t end) {
        uint32_t still = 0;
        while (from + still + 20 < end && Apart(c, end - 2 - still, end - 1 - still) < 0.005f) ++still;
        return still >= 3 ? still + 1 : 0;
    };
    if (ls >= 20) { // the same frames twice? Either copy may be cut a little short or filled up
        const uint32_t tail = held(ls, c.frames), moving = std::min(ls, n - tail);
        float sum = 0;
        int count = 0;
        for (uint32_t f = 0; f < moving; f += 3, ++count) sum += Apart(c, f, ls + f);
        out.doubled = sum / count < (std::abs(static_cast<int>(n) - static_cast<int>(ls)) <= 2 ? 2.5f : 3.0f) && moving * 100 > ls * 85;
        if (out.doubled) {
            // The second copy often ends in the dance's very first pose. That looks like a loop that closes, but the first
            // copy, which stops one frame earlier, shows where the dance really was: go by that one then.
            const bool even = std::abs(static_cast<int>(n) - static_cast<int>(ls)) <= 2;
            out.loose = !even || Apart(c, 0, ls - 1) > Apart(c, ls, c.frames - 1) + 15;
            if (out.loose) {
                c.frames = n = ls - held(0, ls);
                c.data.resize(static_cast<size_t>(c.frames) * c.stride());
                ls = 0;
            }
        }
    }
    const uint32_t last = c.frames - 1, room = n - 12;
    std::vector<float> rest(room), steps(n - 1);
    for (uint32_t f = 0; f < room; ++f) rest[f] = Apart(c, ls + f, last);
    for (uint32_t f = 0; f + 1 < n; ++f) steps[f] = Apart(c, ls + f, ls + f + 1);
    std::sort(steps.begin(), steps.end());
    const float step = steps[steps.size() / 2], quick = steps[steps.size() * 95 / 100]; // turn per frame: usual, and in fast moves
    // Some clips have cuts in them, so the frame after the matching one has to carry on from the end as well.
    const float first = rest[0];
    for (uint32_t f = 0; f + 1 < room; ++f) rest[f] += std::fmax(0.0f, rest[f + 1] - 1.5f * quick - 3);
    rest.pop_back();
    const float least = *std::min_element(rest.begin(), rest.end());
    const bool closes = first < 4 * step + 2 && least > first - 1;
    const bool inner = !closes && least < 3 * step + 1.5f && (out.doubled || (first > 15 && least < 3));
    if (!out.doubled && !inner) return out;
    double length = n, start = 0;
    uint32_t from = 0;
    if (inner) { // the earliest frame that fits as well as the best: a dance may pass its loop's start more than once
        uint32_t j = 0;
        while (rest[j] > least + std::fmax(0.3f, 0.15f * step)) ++j;
        while (j + 1 < rest.size() && rest[j + 1] < rest[j]) ++j;
        from = out.loose ? j : j + 1; // the missing last frame is the one at j
        length = n - from;
        start = from;
    }
    if (out.doubled) {
        c.skip = ls; // the first copy, or nothing when that is the one that is kept
    } else if (ls && Apart(c, ls - 1, ls) > 4 * step + 15 && Apart(c, ls - 1, ls + from) < 2.5f * step + 3) {
        // The intro already leads into the loop, and the start of the dance was repeated between the two.
        c.skip_at = ls;
        c.skip = from;
        start = ls;
    } else {
        start += ls;
    }
    c.loop_start = ls + from;
    c.close_loop();
    out.found = true;
    out.start = start / c.fps;
    out.length = length / c.fps;
    return out;
}

// How far a length is from a whole number of dance loops, and that number; a clip's length is only known to the frame.
inline bool Whole(double seconds, double loop, int& times, bool loose = false)
{
    times = std::max(1, static_cast<int>(seconds / loop + 0.5));
    return std::fabs(seconds - times * loop) <= (loose ? 0.06 * times : std::fmin(0.12, 0.045 * times));
}

// The notes of a song, as loudness rises every 10 ms, to find after how long its beat comes round again.
struct Beat {
    std::vector<float> rise;
    Beat(const std::vector<float>& loud, size_t end)
    {
        float mean = 0;
        for (size_t i = 0; i + 1 < end; ++i) {
            rise.push_back(std::fmax(0.0f, std::log1p(loud[i + 1] / 50) - std::log1p(loud[i] / 50)));
            mean += rise.back();
        }
        for (float& x : rise) x -= mean / rise.size();
    }
    // 1 = the last six seconds are the same as `lag` earlier.
    float Like(size_t lag) const
    {
        if (lag + 150 > rise.size()) return -1;
        const size_t n = std::min<size_t>(600, rise.size() - lag);
        const float* a = &rise[rise.size() - n];
        const float* b = a - lag;
        float ab = 0, aa = 1e-6f, bb = 1e-6f;
        for (size_t i = 0; i < n; ++i) { ab += a[i] * b[i]; aa += a[i] * a[i]; bb += b[i] * b[i]; }
        return ab / std::sqrt(aa * bb);
    }
    // The time closest to a number of dance loops after which the beat fits best, in seconds; 0 = there is no clear one.
    double Fit(double loop, int most, int& times) const
    {
        float top = 0.15f;
        size_t at = 0;
        for (int k = 1; k <= most; ++k) {
            const size_t mid = static_cast<size_t>(k * loop * 100 + 0.5), around = std::min<size_t>(20, 5 + 4 * k);
            for (size_t lag = mid > around + 50 ? mid - around : 50; lag <= mid + around; ++lag) {
                const float like = Like(lag);
                if (like > top) { top = like; at = lag; times = k; }
            }
        }
        if (!at) return 0;
        const float l = Like(at - 1), r = Like(at + 1), bend = l - 2 * top + r;
        return (at + (bend < -1e-6f ? std::fmax(-0.5f, std::fmin(0.5f, 0.5f * (l - r) / bend)) : 0.0f)) / 100.0;
    }
};

enum How { kRepeats, kFromStart, kFromLoop, kInside, kOnce, kOnBeat, kOwn };

// Joins the song again and sets what repeats. Returns the length one dance loop should have to stay in step with it.
inline double FixSong(Music& m, const Dance& d, bool cut, How* how = nullptr)
{
    How none;
    if (!how) how = &none;
    *how = kOwn;
    const Wave& a = m.intro;
    const Wave& b = m.loop;
    if (!m.hasLoop || b.format.wBitsPerSample != 16 || !b.format.nSamplesPerSec || !b.format.nChannels ||
        (m.hasIntro && memcmp(&a.format, &b.format, 16))) return d.length;
    const double rate = b.format.nSamplesPerSec;
    const size_t ch = b.format.nChannels;
    std::vector<short> song;
    if (m.hasIntro) song.assign(reinterpret_cast<const short*>(a.pcm.data()), reinterpret_cast<const short*>(a.pcm.data() + a.pcm.size()));
    song.insert(song.end(), reinterpret_cast<const short*>(b.pcm.data()), reinterpret_cast<const short*>(b.pcm.data() + b.pcm.size()));
    const size_t frames = song.size() / ch;

    // Where the sound ends: the last 10 ms above a 250th of the loudest. Silence after it is the converter's filling.
    const size_t block = static_cast<size_t>(rate / 100);
    std::vector<float> loud(frames / block);
    for (size_t i = 0; i < loud.size(); ++i) {
        double sum = 0;
        for (size_t k = i * block * ch; k < (i + 1) * block * ch; ++k) sum += static_cast<double>(song[k]) * song[k];
        loud[i] = static_cast<float>(std::sqrt(sum / (block * ch)));
    }
    if (loud.empty()) return d.length;
    const float floor = *std::max_element(loud.begin(), loud.end()) * 0.004f;
    size_t heard = loud.size(), strong;
    while (heard && loud[heard - 1] <= floor) --heard;
    strong = heard;
    while (strong && loud[strong - 1] <= floor * 15) --strong;
    if (!heard) return d.length;
    const bool silent = frames - heard * block > rate * 0.15;
    const size_t end = silent ? heard * block : frames;
    const double sound = end / rate;
    const bool stops = heard - strong <= 4 && sound > 4; // a song that ends at full level, not a sound that rings out

    double begin = 0, period = 0, loop = d.length;
    int times = 1;

    // 1. The end of the song has been heard before, some dance loops earlier: the same samples again.
    std::vector<float> mono(end);
    for (size_t i = 0; i < end; ++i) { float s = 0; for (size_t c = 0; c < ch; ++c) s += song[i * ch + c]; mono[i] = s; }
    const size_t coarse = 8;
    std::vector<float> thin(end / coarse);
    for (size_t i = 0; i < thin.size(); ++i) { thin[i] = 0; for (size_t k = 0; k < coarse; ++k) thin[i] += mono[i * coarse + k]; }
    const auto best = [](const std::vector<float>& s, size_t tail, size_t w, size_t back0, size_t back1, size_t& at) {
        float top = -1;
        const float* x = &s[tail - w];
        double xx = 1;
        for (size_t i = 0; i < w; ++i) xx += static_cast<double>(x[i]) * x[i];
        for (size_t back = back0; back <= back1 && back + w <= tail; ++back) {
            const float* y = x - back;
            float xy = 0, yy = 1;
            for (size_t i = 0; i < w; ++i) { xy += x[i] * y[i]; yy += y[i] * y[i]; }
            const float like = static_cast<float>(xy / std::sqrt(xx * yy));
            if (like > top) { top = like; at = back; }
        }
        return top;
    };
    float top = 0;
    for (int k = 1; k <= 8 && k * d.length < sound - 0.6; ++k) {
        const size_t w = static_cast<size_t>(std::fmin(1.0, (sound - k * d.length) * 0.6) * rate / coarse);
        const size_t mid = static_cast<size_t>(k * d.length * rate / coarse), around = static_cast<size_t>(0.06 * rate / coarse);
        size_t at = mid;
        if (best(thin, thin.size(), w, mid - std::min(mid - 1, around), mid + around, at) < 0.85f) continue;
        const float like = best(mono, end, w * coarse / 3, at * coarse - coarse, at * coarse + coarse, at);
        if (like > std::fmax(0.9f, top + 0.02f)) { top = like; times = k; period = at / rate; begin = sound - period; *how = kRepeats; }
    }
    if (!period) {
        const Beat beat(loud, std::min(heard, end / block));
        double inside, fits;
        int k = 1;
        if (Whole(sound, d.length, times, d.loose)) { // 2. all of it repeats
            period = sound;
            loop = period / times;
            *how = kFromStart;
        } else if (silent && sound > 3 && (inside = std::floor(d.length / sound + 0.5)) > 1 && std::fabs(d.length - inside * sound) < 0.1) {
            period = sound; // 3. several times per dance
            loop = period * inside;
            *how = kInside;
        } else if (silent && !stops && !(sound > d.start + 0.3 && Whole(sound - d.start, d.length, times))) {
            begin = std::fmin(d.start, sound); // 4. sounds of the moves themselves
            times = std::max(1, static_cast<int>(std::ceil((strong * block / rate - d.start - 1) / d.length)));
            period = times * d.length;
            *how = kOnce;
        } else if ((fits = beat.Fit(d.length, std::max(1, std::min(8, static_cast<int>((sound + 0.1) / d.length))), k)) > 0) {
            loop = fits / k;
            const auto after = [&](double t) { return beat.Like(static_cast<size_t>(std::fmod(t, loop) * 100 + 0.5)); };
            const double rest = static_cast<double>(b.pcm.size()) / b.format.nBlockAlign / rate;
            if (!cut) { // 5. the whole song is there, and repeats either from its start or from the part after the intro
                *how = !m.hasIntro || after(sound) >= after(rest) ? kOwn : kFromLoop;
                period = *how == kOwn ? sound : rest;
            } else { // 6. cut off before its end: back by as many dances as the beat allows
                *how = kOnBeat;
                period = fits;
            }
            begin = sound - period;
            if (std::fabs(loop / d.length - 1) > 0.045) loop = d.length;
        } else if (cut && !silent && (times = static_cast<int>(sound / d.length)) > 0) {
            period = times * d.length;
            begin = sound - period;
            *how = kOnBeat;
        } else {
            period = sound; // 7. nothing to go by: from the start
        }
    } else {
        loop = period / times;
    }

    const size_t first = static_cast<size_t>(begin * rate + 0.5), length = static_cast<size_t>(period * rate + 0.5);
    song.resize((first + length) * ch, 0);
    if (*how == kOnBeat) { // two different moments of the song meet: 40 ms from one into the other
        const size_t fade = std::min(first, static_cast<size_t>(rate * 0.04));
        for (size_t i = 0; i < fade; ++i) {
            const float w = (i + 1.0f) / (fade + 1);
            for (size_t c = 0; c < ch; ++c) {
                short& to = song[(first + length - fade + i) * ch + c];
                to = static_cast<short>(to * std::sqrt(1 - w) + song[(first - fade + i) * ch + c] * std::sqrt(w));
            }
        }
    }
    m.loop.pcm.assign(reinterpret_cast<const uint8_t*>(song.data()), reinterpret_cast<const uint8_t*>(song.data() + song.size()));
    m.loop.begin = static_cast<uint32_t>(first);
    m.loop.length = static_cast<uint32_t>(length);
    m.intro = Wave();
    m.hasIntro = false;
    return loop;
}

// Speed at which the song has to play so that its repeat lasts `dance` seconds instead of `song`; clips are only exact to
// the frame, songs to the sample.
inline float Speed(double song, double dance)
{
    return dance > 0.1 && song > 0.1 && std::fabs(dance / song - 1) < 0.045 ? static_cast<float>(song / dance) : 1.0f;
}

// Makes the song of an imported emote repeat with its dance. `clip` is the clip as it is in the file.
inline float Match(Music& m, vip::Clip& clip)
{
    if (!clip.loop || !m.hasLoop || !m.loop.format.nBlockAlign || !m.loop.format.nSamplesPerSec) return 1;
    const double part = clip.duration() - clip.intro_duration();
    const Dance d = FixClip(clip);
    if (d.found) return Speed(FixSong(m, d, d.doubled && std::fabs(m.loop.Seconds() - part) < 0.05), d.length);
    int times; // its loop is in the right place: the song is left as it is
    const double full = m.loop.Seconds();
    return part > 0.1 && full > 0.5 * part && Whole(full, part, times) ? Speed(full / times, part) : 1;
}

} // namespace loopfix
