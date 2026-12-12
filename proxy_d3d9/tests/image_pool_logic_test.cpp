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

// ---- PendingImageLogic (image-decode serialization + pending-image pass, issue #25) ----

void TestPendingPushGrowsAndDoubles()
{
    PendingImageLogic::GrowableList list;
    char tokens[3000][1] = {};
    for (int i = 0; i < 3000; ++i) {
        PendingImageLogic::Push(list, tokens[i], realloc);
    }
    CHECK(!list.oom);
    CHECK(list.count == 3000);
    CHECK(list.cap >= 3000);
    // Doubling from a 1024 start: 1024 -> 2048 -> 4096, never shrinks, every pushed
    // pointer is present in order.
    for (int i = 0; i < 3000; ++i) CHECK(list.items[i] == tokens[i]);
    free(list.items);
}

void* FailingRealloc(void*, size_t) { return nullptr; }

void TestPendingPushReportsOomWithoutLosingEarlierEntries()
{
    PendingImageLogic::GrowableList list;
    char a[1] = {}, b[1] = {};
    PendingImageLogic::Push(list, a, realloc);
    PendingImageLogic::Push(list, b, realloc);
    CHECK(!list.oom);
    CHECK(list.count == 2);
    // Force the list to its capacity, then fail the next grow.
    while (list.count < list.cap) PendingImageLogic::Push(list, a, realloc);
    PendingImageLogic::Push(list, b, FailingRealloc);
    CHECK(list.oom);
    // The entries collected before the failed grow are still there.
    CHECK(list.items[0] == a);
    CHECK(list.items[1] == b);
    free(list.items);
}

// The real invariant: a header seen (and bit-cleared) in phase 1 must never be
// collected again in phase 2, even when phase 2's own array holds a pointer to the
// identical header object (the real pass's "array" and "enumerator" are two
// different native views over the same asset table, so the same GfxImage* can
// legitimately appear in both). Both phase arrays hold POINTERS here, exactly like
// the real header-pointer-based pass, so aliasing is real aliasing, not an
// independent copy that would defeat the whole point of the ordering.
void TestPendingTwoPhaseNeverCollectsTwice()
{
    PendingImageLogic::FakeHeader headers[5];
    headers[0].pending = true;  // seen only in phase 1
    headers[1].pending = true;  // seen in BOTH phase 1 and phase 2 -- must collect once
    headers[2].pending = false; // never pending -- must never collect
    headers[3].pending = true;  // seen only in phase 2
    headers[4].typeTag = 0xB; headers[4].pending = true; // wrong type tag -- phase 2 must skip it

    PendingImageLogic::FakeHeader* phase1[] = { &headers[0], &headers[1] };
    PendingImageLogic::FakeHeader* phase2[] = { &headers[1], &headers[2], &headers[3], &headers[4] };

    PendingImageLogic::GrowableList out;
    PendingImageLogic::RunTwoPhaseCollect(phase1, 2, phase2, 4, out, realloc);

    // headers[1] is collected once: phase 1 clears its real (shared) pending bit, so
    // when phase 2's loop reaches the SAME object (phase2[0] == &headers[1]) it sees
    // pending == false and correctly skips it.
    CHECK(out.count == 3); // headers[0], headers[1], headers[3] -- NOT headers[2] (never pending)
                            // and NOT headers[4] (wrong type tag)
    CHECK(out.items[0] == &headers[0]);
    CHECK(out.items[1] == &headers[1]);
    CHECK(out.items[2] == &headers[3]);
    CHECK(!headers[0].pending);
    CHECK(!headers[1].pending);
    CHECK(headers[2].pending == false); // was never pending to begin with
    CHECK(!headers[3].pending);
    CHECK(headers[4].pending); // wrong type tag: untouched, still pending
    free(out.items);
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
    TestPendingPushGrowsAndDoubles();
    TestPendingPushReportsOomWithoutLosingEarlierEntries();
    TestPendingTwoPhaseNeverCollectsTwice();

    if (g_failed) { printf("%d check(s) FAILED\n", g_failed); return 1; }
    printf("image pool logic tests: all passed\n");
    return 0;
}
