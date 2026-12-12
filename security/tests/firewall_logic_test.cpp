// Offline test for the firewall's rate limiting. No game needed:  cl /EHsc /std:c++17 firewall_logic_test.cpp
#include "../proxy_d3d9/src/firewall_logic.h"
#include <cstdio>

static int g_failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++g_failures; } } while (0)

static netfw::RateLimiter g_limiter; // too large for the stack to be comfortable
static const netfw::Limits kLimits = { 10, 4, 100, 40 };

int main()
{
    unsigned char a[24] = { 4, 0, 0, 0, 10, 0, 0, 1 };
    unsigned char b[24] = { 4, 0, 0, 0, 10, 0, 0, 2 };
    unsigned char samePortDiffers[24] = { 4, 0, 0, 0, 10, 0, 0, 1, 0x34, 0x12 };
    unsigned char loopback[24] = { 2 };
    CHECK(netfw::IsExempt(loopback) && !netfw::IsExempt(a));
    CHECK(netfw::SourceKey(a) != netfw::SourceKey(b));
    CHECK(netfw::SourceKey(a) == netfw::SourceKey(samePortDiffers));

    int passed = 0;
    for (int i = 0; i < 50; ++i) passed += g_limiter.Allow(1, 1000, kLimits);
    CHECK(passed == 10);                               // burst from one source
    CHECK(g_limiter.Allow(2, 1000, kLimits));          // another source is unaffected
    CHECK(g_limiter.Allow(1, 1250, kLimits));          // one token back after 250 ms
    CHECK(!g_limiter.Allow(1, 1250, kLimits));

    passed = 0;                                        // one request a second is never refused
    for (int i = 0; i < 1000; ++i) passed += g_limiter.Allow(3, 100000 + i * 1000ull, kLimits);
    CHECK(passed == 1000);

    g_limiter = netfw::RateLimiter{};                  // forged sources: only the shared bucket holds
    passed = 0;
    for (int i = 0; i < 10000; ++i) passed += g_limiter.Allow(1000 + i, 5000, kLimits);
    CHECK(passed == 100);
    passed = 0;
    for (int i = 0; i < 10000; ++i) passed += g_limiter.Allow(50000 + i, 6000, kLimits);
    CHECK(passed == 40);                               // and refills at its own rate

    g_limiter = netfw::RateLimiter{};                  // one noisy source cannot drain the shared bucket
    for (int i = 0; i < 100000; ++i) g_limiter.Allow(7, 1000, kLimits);
    CHECK(g_limiter.Allow(8, 1000, kLimits));

    CHECK(!g_limiter.Allow(7, 500, kLimits));          // a clock that steps back adds nothing
    std::printf(g_failures ? "%d failure(s)\n" : "firewall logic: all checks passed\n", g_failures);
    return g_failures ? 1 : 0;
}
