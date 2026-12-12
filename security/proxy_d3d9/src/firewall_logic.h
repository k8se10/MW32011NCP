// firewall_logic.h -- the rate limiting used by the in-process firewall (firewall.cpp). No game or Windows
// dependencies, so tests/firewall_logic_test.cpp can exercise it offline.
#pragma once
#include <cstdint>
#include <cstring>

namespace netfw {

// The game's network address is 24 bytes: type at 0, IPv4 at 4, a handle index at 20 (re_notes/firewall_design.md).
constexpr uint32_t kAddrTypeBot = 0;
constexpr uint32_t kAddrTypeLoopback = 2;

// Local senders are never limited.
inline bool IsExempt(const void* adr)
{
    uint32_t type;
    memcpy(&type, adr, sizeof(type));
    return type == kAddrTypeBot || type == kAddrTypeLoopback;
}

// One source, ignoring the port so that changing ports does not buy a new allowance.
inline uint64_t SourceKey(const void* adr)
{
    const unsigned char* p = static_cast<const unsigned char*>(adr);
    uint64_t h = 1469598103934665603ULL; // FNV-1a
    const int offsets[] = { 0, 1, 2, 3, 4, 5, 6, 7, 20, 21, 22, 23 };
    for (int off : offsets) h = (h ^ p[off]) * 1099511628211ULL;
    return h;
}

struct Bucket {
    uint64_t key = 0;
    uint64_t lastMs = 0;
    uint32_t milliTokens = 0;
    bool used = false;
};

// Refills at `perSecond`, holds at most `burst`, and takes one token if there is one.
inline bool TakeToken(Bucket& b, uint64_t nowMs, uint32_t burst, uint32_t perSecond)
{
    const uint64_t full = static_cast<uint64_t>(burst) * 1000;
    if (!b.used) {
        b.used = true;
        b.milliTokens = static_cast<uint32_t>(full);
    } else if (nowMs > b.lastMs) {
        uint64_t elapsed = nowMs - b.lastMs;
        if (elapsed > 3600000) elapsed = 3600000; // no overflow after a long idle
        uint64_t tokens = b.milliTokens + elapsed * perSecond;
        b.milliTokens = static_cast<uint32_t>(tokens > full ? full : tokens);
    }
    b.lastMs = nowMs;
    if (b.milliTokens < 1000) return false;
    b.milliTokens -= 1000;
    return true;
}

struct Limits {
    uint32_t sourceBurst, sourcePerSecond;
    uint32_t globalBurst, globalPerSecond;
};

// One rule: a bucket per source (fixed table, least recently seen replaced) plus one for everybody, which is what
// still holds when the source addresses are forged.
struct RateLimiter {
    static constexpr int kSources = 256;
    Bucket sources[kSources];
    Bucket global;

    bool Allow(uint64_t key, uint64_t nowMs, const Limits& limits)
    {
        int slot = -1, oldest = 0;
        for (int i = 0; i < kSources; ++i) {
            if (sources[i].used && sources[i].key == key) { slot = i; break; }
            if (!sources[i].used) { oldest = i; break; } // entries fill in order, so nothing follows
            if (sources[i].lastMs < sources[oldest].lastMs) oldest = i;
        }
        if (slot < 0) {
            slot = oldest;
            sources[slot] = Bucket{};
            sources[slot].key = key;
        }
        // A source over its own limit does not use up the shared allowance.
        if (!TakeToken(sources[slot], nowMs, limits.sourceBurst, limits.sourcePerSecond)) return false;
        return TakeToken(global, nowMs, limits.globalBurst, limits.globalPerSecond);
    }
};

} // namespace netfw
