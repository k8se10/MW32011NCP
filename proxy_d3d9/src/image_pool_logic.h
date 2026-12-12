// image_pool_logic.h -- the pure, no-game-dependency logic behind the image asset-pool
// expansion feature (analog_input_hooks_x64.cpp, "Image asset-pool exhaustion overflow",
// 2026-09-29/2026-10-01). Factored out so tests/image_pool_logic_test.cpp can stress these
// exact invariants (chain shape, bounded-walk safety, in-range check) without a game
// process, a resolved signature, or any real pointer into the game's own memory.
//
// Everything here is plain pointer arithmetic over a caller-supplied buffer -- no SEH,
// no globals, no g_modConfig. The real hook functions in analog_input_hooks_x64.cpp wrap
// calls to BuildImagePoolChain/WalkContainsImagePoolFreeList with their own SEH boundary
// (a wild pointer is only ever possible against REAL, possibly-corrupted game memory --
// a test-built chain is always valid, so the test file itself needs none).
#pragma once
#include <cstddef>
#include <cstdint>

namespace ImagePoolLogic {

// Builds a singly linked intrusive free-list chain over `objectCount` objects, each
// `stride` bytes apart, starting at `base`. Object i's first 8 bytes (a `void*`) point
// to object i+1; the last object's first 8 bytes are nullptr. Matches the real native
// initializer's own exact chain shape (FUN_1400a4e50, known_issues_x64.md issue #13) --
// this function doesn't reproduce the native code, it reproduces the same INVARIANT the
// decompile confirmed that code holds, so a test can check Hook_ImagePoolInitX64's own
// chain-building loops against it directly.
//
// `objectCount == 0` is a safe no-op. Caller guarantees `base` has at least
// `objectCount * stride` bytes.
inline void BuildImagePoolChain(void* base, long long objectCount, size_t stride)
{
    if (objectCount <= 0) return;
    char* b = static_cast<char*>(base);
    for (long long i = 0; i < objectCount - 1; ++i) {
        *reinterpret_cast<void**>(b + i * stride) = b + (i + 1) * stride;
    }
    *reinterpret_cast<void**>(b + (objectCount - 1) * stride) = nullptr;
}

// Walks a free-list chain starting at `head`, looking for `target`, for at most
// `maxSteps` hops. Returns true the moment `target` is seen; false if the chain ends
// (a nullptr "next") or `maxSteps` is exhausted first. `maxSteps` exists so a corrupted
// chain (a cycle, or a chain that never terminates) can't turn this into an infinite
// loop -- same bound this feature's own real IsAddressOnImageFreeListX64 uses, just
// expressed as a parameter here instead of a captured global, so a test can exercise
// the "intentionally too short to find it" and "a cycle, caught by the cap" cases
// directly rather than only the real pool's one real-world size.
//
// No SEH here -- this function assumes every "next" pointer it follows is readable.
// The real hook wraps its own call to this in a single __try/__except (a wild pointer
// is only reachable against real, possibly-corrupted game memory; chasing one all the
// way down is exactly what the bound above already stops, whether or not it also
// faults) -- a test-built chain never has a wild pointer, so the test file needs no SEH.
inline bool WalkContainsImagePoolFreeList(void* head, void* target, long long maxSteps)
{
    void* cur = head;
    for (long long i = 0; i < maxSteps && cur != nullptr; ++i) {
        if (cur == target) return true;
        cur = *reinterpret_cast<void**>(cur);
    }
    return false;
}

// True if `addr` falls inside [lo, hi) -- the exact comparison
// Hook_ImagePoolAllocX64 uses to decide whether a popped object came from this
// feature's own expanded buffer. Pulled out so the half-open-interval edge cases
// (addr == lo, addr == hi, addr one byte before hi) have one tested definition
// instead of being re-derived at each call site.
inline bool AddressInRange(const void* addr, const void* lo, const void* hi)
{
    const auto a = reinterpret_cast<uintptr_t>(addr);
    const auto l = reinterpret_cast<uintptr_t>(lo);
    const auto h = reinterpret_cast<uintptr_t>(hi);
    return a >= l && a < h;
}

} // namespace ImagePoolLogic

// The pure, no-game-dependency logic behind the pending-image pass replacement
// (image_asset_pool_x64.cpp, "Image-decode serialization + pending-image pass
// replacement", 2026-12-08, known_issues_x64.md issue #25). The real native pass
// (FUN_1400a6d90) runs in two phases over the SAME header flag byte: phase 1 is an
// asset-type-0xA enumerator callback (CollectPendingImageCbX64 in the real code),
// phase 2 is a second walk of a separate pending-asset-list array, re-checking type
// tag 0xA and the SAME pending bit. Because phase 1 clears the bit as it collects,
// anything phase 1 already saw is correctly skipped by phase 2 -- that ordering is
// the one real invariant worth testing (a header must never be collected twice, and
// every collected header's bit must end up cleared), not the bit value's own meaning.
namespace PendingImageLogic {

// Growable list with the native pass's exact failure mode: a 1024-start, doubling
// capacity (matching PendingImageListPushX64), and a sticky "oom" flag rather than a
// silent drop or a crash -- one allocation failure must not lose track of every
// earlier successfully-collected entry.
struct GrowableList {
    void** items = nullptr;
    size_t count = 0;
    size_t cap = 0;
    bool oom = false;
};

inline void Push(GrowableList& list, void* item, void* (*reallocFn)(void*, size_t))
{
    if (list.count == list.cap) {
        const size_t newCap = list.cap ? list.cap * 2 : 1024;
        void** grown = static_cast<void**>(reallocFn(list.items, newCap * sizeof(void*)));
        if (!grown) { list.oom = true; return; }
        list.items = grown;
        list.cap = newCap;
    }
    list.items[list.count++] = item;
}

// One simulated GfxImage-like header: a type tag (phase 2 only collects tag == 0xA,
// matching the real pass's own filter) and a pending-load flag. Pure test/model data,
// never a real pointer into the game.
struct FakeHeader {
    int typeTag = 0xA;
    bool pending = false;
};

// Runs the exact two-phase sequence the native pass (and this feature's own
// reimplementation) uses: phase 1 walks `phase1` (the enumerator's own candidates,
// already filtered to type 0xA the way the real callback only ever receives type-0xA
// headers) and collects+clears every pending one; phase 2 walks `phase2` (the second
// list, which may legitimately alias phase1 -- the real array and the real
// enumerator are two different native views over the SAME asset table, so the same
// GfxImage* pointer can appear in both) and collects anything STILL pending with a
// matching type tag. Both phase arrays hold POINTERS, not copies, so aliasing (the
// same FakeHeader appearing in both arrays) is modeled exactly the way the real pass
// deals in `void* header` pointers throughout, never header copies. Returns the
// collected pointers in the same relative order the real pass produces them (phase 1
// entries first, in their given order, then phase 2 entries in their given order)
// via `outList`.
inline void RunTwoPhaseCollect(FakeHeader* const* phase1, size_t phase1Count,
                                FakeHeader* const* phase2, size_t phase2Count,
                                GrowableList& outList, void* (*reallocFn)(void*, size_t))
{
    for (size_t i = 0; i < phase1Count; ++i) {
        if (phase1[i]->pending) {
            phase1[i]->pending = false;
            Push(outList, phase1[i], reallocFn);
        }
    }
    for (size_t i = 0; i < phase2Count; ++i) {
        if (phase2[i]->typeTag == 0xA && phase2[i]->pending) {
            phase2[i]->pending = false;
            Push(outList, phase2[i], reallocFn);
        }
    }
}

} // namespace PendingImageLogic
