#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <algorithm>
#include <limits>
namespace vip {
struct MusicLoopRegion { uint32_t begin = 0, length = 0; };
inline MusicLoopRegion pcm16_loop_region(const int16_t* pcm, size_t frames, uint16_t channels, uint32_t rate) {
    if (!pcm || !frames || !channels || !rate || frames > (std::numeric_limits<uint32_t>::max)() / channels)
        return {};
    int peak = 0;
    for (size_t i = 0; i < frames * channels; ++i)
        peak = std::max(peak, std::abs(static_cast<int>(pcm[i])));
    if (!peak) return {};
    const int threshold = std::max(1, std::min(16, peak / 1024));
    auto audible = [&](size_t frame) {
        for (uint16_t channel = 0; channel < channels; ++channel)
            if (std::abs(static_cast<int>(pcm[frame * channels + channel])) > threshold) return true;
        return false;
    };
    size_t first = 0, end = frames;
    while (first < end && !audible(first)) ++first;
    while (end > first && !audible(end - 1)) --end;
    if (first == end) return {};
    const size_t minimum = std::max<size_t>(1, rate / 100), guard = std::max<size_t>(1, rate / 500);
    const size_t begin = first >= minimum ? (first > guard ? first - guard : 0) : 0;
    end = frames - end >= minimum ? std::min(frames, end + guard) : frames;
    if (begin == 0 && end == frames) return {};
    return {static_cast<uint32_t>(begin), static_cast<uint32_t>(end - begin)};
}
}
