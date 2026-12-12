// Offline tests for the image asset-pool expansion feature's pure logic (image_pool_logic.h).
// No game needed. Build and run with tools/run_offline_tests.bat.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "../src/image_pool_logic.h"

namespace {
int g_failed = 0;
#define CHECK(x) do { if (!(x)) { ++g_failed; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

constexpr size_t kStride = 40; // matches kImagePoolObjectStrideX64

// Walks a chain built by BuildImagePoolChain and returns how many objects it visits
// before hitting nullptr, bailing out at `cap` so a test bug here can't hang either.
long long ChainLength(void* head, long long cap)
{
    void* cur = head;
    long long n = 0;
    while (cur != nullptr && n < cap) { cur = *reinterpret_cast<void**>(cur); ++n; }
    return n;
}

void TestChainShapeAndCount()
{
    for (long long count : { 1LL, 2LL, 3LL, 4448LL, 20000LL }) {
        std::vector<char> buf(static_cast<size_t>(count) * kStride);
        ImagePoolLogic::BuildImagePoolChain(buf.data(), count, kStride);
        // Every object's "next" is exactly stride bytes further, except the last (nullptr).
        for (long long i = 0; i < count - 1; ++i) {
            void* next = *reinterpret_cast<void**>(buf.data() + i * kStride);
            CHECK(next == buf.data() + (i + 1) * kStride);
        }
        void* lastNext = *reinterpret_cast<void**>(buf.data() + (count - 1) * kStride);
        CHECK(lastNext == nullptr);
        CHECK(ChainLength(buf.data(), count + 16) == count);
    }
}

void TestZeroCountIsNoOp()
{
    char sentinel[kStride] = {};
    memset(sentinel, 0xCD, sizeof(sentinel));
    std::vector<char> before(sentinel, sentinel + sizeof(sentinel));
    ImagePoolLogic::BuildImagePoolChain(sentinel, 0, kStride);
    CHECK(memcmp(sentinel, before.data(), sizeof(sentinel)) == 0); // untouched
}

void TestWalkFindsEveryRealMember()
{
    constexpr long long kCount = 100;
    std::vector<char> buf(static_cast<size_t>(kCount) * kStride);
    ImagePoolLogic::BuildImagePoolChain(buf.data(), kCount, kStride);
    void* head = buf.data();
    for (long long i = 0; i < kCount; ++i) {
        void* target = buf.data() + i * kStride;
        CHECK(ImagePoolLogic::WalkContainsImagePoolFreeList(head, target, kCount + 16));
    }
}

void TestWalkRejectsAddressNotOnChain()
{
    constexpr long long kCount = 50;
    std::vector<char> buf(static_cast<size_t>(kCount) * kStride);
    ImagePoolLogic::BuildImagePoolChain(buf.data(), kCount, kStride);
    char elsewhere[kStride] = {};
    CHECK(!ImagePoolLogic::WalkContainsImagePoolFreeList(buf.data(), elsewhere, kCount + 16));
    CHECK(!ImagePoolLogic::WalkContainsImagePoolFreeList(nullptr, buf.data(), kCount + 16));
}

// A corrupted free list (a cycle) must not hang the walk -- the real bug class this bound
// exists to guard against (analog_input_hooks_x64.cpp's own header comment on
// IsAddressOnImageFreeListX64).
void TestWalkCapStopsACycle()
{
    constexpr long long kCount = 10;
    std::vector<char> buf(static_cast<size_t>(kCount) * kStride);
    ImagePoolLogic::BuildImagePoolChain(buf.data(), kCount, kStride);
    // Point the last object back at the first -- a real cycle.
    *reinterpret_cast<void**>(buf.data() + (kCount - 1) * kStride) = buf.data();
    char notInChain[kStride] = {};
    // Must terminate (this call returning at all is the real assertion) and report false.
    CHECK(!ImagePoolLogic::WalkContainsImagePoolFreeList(buf.data(), notInChain, kCount * 4));
    // A real member is still found even with the cycle present.
    CHECK(ImagePoolLogic::WalkContainsImagePoolFreeList(buf.data(), buf.data() + 3 * kStride, kCount * 4));
}

void TestWalkRespectsMaxSteps()
{
    constexpr long long kCount = 20;
    std::vector<char> buf(static_cast<size_t>(kCount) * kStride);
    ImagePoolLogic::BuildImagePoolChain(buf.data(), kCount, kStride);
    void* farTarget = buf.data() + (kCount - 1) * kStride;
    // Reachable with enough steps...
    CHECK(ImagePoolLogic::WalkContainsImagePoolFreeList(buf.data(), farTarget, kCount));
    // ...but not if the cap is deliberately too small to reach it.
    CHECK(!ImagePoolLogic::WalkContainsImagePoolFreeList(buf.data(), farTarget, kCount - 5));
}

void TestAddressInRange()
{
    char buf[100] = {};
    void* lo = buf;
    void* hi = buf + 100;
    CHECK(ImagePoolLogic::AddressInRange(buf, lo, hi));           // == lo: in range
    CHECK(ImagePoolLogic::AddressInRange(buf + 99, lo, hi));      // last valid byte: in range
    CHECK(!ImagePoolLogic::AddressInRange(buf + 100, lo, hi));    // == hi: out (half-open)
    CHECK(!ImagePoolLogic::AddressInRange(buf - 1, lo, hi));      // one before lo: out
    CHECK(!ImagePoolLogic::AddressInRange(nullptr, lo, hi));
}

// Mirrors Hook_ImagePoolInitX64's own split construction: a main chain followed
// immediately by a held-back reserve chain in the same buffer, neither linked to the
// other at construction time (image_pool_logic.h's own header comment on why).
void TestSplitMainAndReserveChainsDoNotCross()
{
    constexpr long long kMainCount = 4448;
    constexpr long long kReserveCount = 2000;
    constexpr long long kTotal = kMainCount + kReserveCount;
    std::vector<char> buf(static_cast<size_t>(kTotal) * kStride);
    char* base = buf.data();
    ImagePoolLogic::BuildImagePoolChain(base, kMainCount, kStride);
    ImagePoolLogic::BuildImagePoolChain(base + kMainCount * kStride, kReserveCount, kStride);

    void* mainHead = base;
    void* reserveHead = base + kMainCount * kStride;
    CHECK(ChainLength(mainHead, kTotal) == kMainCount);     // main chain stops at its own end
    CHECK(ChainLength(reserveHead, kTotal) == kReserveCount);
    // No reserve object is reachable from the main chain before they're spliced together.
    void* reserveMid = base + (kMainCount + kReserveCount / 2) * kStride;
    CHECK(!ImagePoolLogic::WalkContainsImagePoolFreeList(mainHead, reserveMid, kTotal + 16));
    // Splicing (the real recovery path's own one-liner: overwrite the live head)
    // makes the reserve immediately walkable from that point on.
    void* splicedHead = reserveHead;
    CHECK(ImagePoolLogic::WalkContainsImagePoolFreeList(splicedHead, reserveMid, kTotal + 16));
}

} // namespace

int main()
{
    TestChainShapeAndCount();
    TestZeroCountIsNoOp();
    TestWalkFindsEveryRealMember();
    TestWalkRejectsAddressNotOnChain();
    TestWalkCapStopsACycle();
    TestWalkRespectsMaxSteps();
    TestAddressInRange();
    TestSplitMainAndReserveChainsDoNotCross();

    if (g_failed) { printf("%d check(s) FAILED\n", g_failed); return 1; }
    printf("image pool logic tests: all passed\n");
    return 0;
}
