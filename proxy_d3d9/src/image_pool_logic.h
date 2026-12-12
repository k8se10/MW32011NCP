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
