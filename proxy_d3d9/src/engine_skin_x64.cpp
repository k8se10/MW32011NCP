// Characters' skin is worked out corner by corner on the processor. The 32-bit game did two steps of it with one MMX
// instruction each: four small numbers become decimals, eight numbers become small again. The compiler for 64 bits has no
// MMX any more, and in the game's 64-bit version both steps were written out by hand, a byte at a time through memory: some
// fifty instructions each, several times for every corner of every character. With a crowd in view that alone was nearly half
// of all the time spent on skin (measured 2026-12-31).
//
// Here both are a handful of SSE2 instructions again (every x64 processor has SSE2). The new code is written over the old,
// uses only registers the old code changed too or puts them back (the compiler may have relied on that), and is first tried
// against the old: if a single result differs, nothing is changed. Single player only, found by signature.
#include "signature_scan.h"
#if defined(_M_X64) || defined(_WIN64)

#include <windows.h>
#include <cstdint>
#include <cstring>
#include <emmintrin.h>

void LogFromController(const char* msg); // dllmain.cpp

namespace {

// movd xmm0,ecx; pxor xmm1,xmm1; punpcklbw xmm0,xmm1; punpcklwd xmm0,xmm1; cvtdq2ps xmm0,xmm0; ret
const uint8_t kWiden[] = {
    0x66, 0x0F, 0x6E, 0xC1, 0x66, 0x0F, 0xEF, 0xC9, 0x66, 0x0F, 0x60, 0xC1, 0x66, 0x0F, 0x61, 0xC1, 0x0F, 0x5B, 0xC0, 0xC3,
};

const uint8_t kNarrow[] = {
    0x48, 0x83, 0xEC, 0x28,             // sub rsp,28h
    0x0F, 0x11, 0x04, 0x24,             // movups [rsp],xmm0
    0x0F, 0x11, 0x4C, 0x24, 0x10,       // movups [rsp+10h],xmm1
    0x66, 0x48, 0x0F, 0x6E, 0xC1,       // movq xmm0,rcx
    0x66, 0x48, 0x0F, 0x6E, 0xCA,       // movq xmm1,rdx
    0x66, 0x0F, 0x6C, 0xC1,             // punpcklqdq xmm0,xmm1
    0x66, 0x0F, 0x75, 0xC9,             // pcmpeqw xmm1,xmm1
    0x66, 0x0F, 0x71, 0xF1, 0x08,       // psllw xmm1,8
    0x66, 0x0F, 0xDD, 0xC1,             // paddusw xmm0,xmm1
    0x66, 0x0F, 0xD9, 0xC1,             // psubusw xmm0,xmm1   (what was more than 255 is 255 now)
    0x66, 0x0F, 0x67, 0xC0,             // packuswb xmm0,xmm0
    0x66, 0x48, 0x0F, 0x7E, 0xC0,       // movq rax,xmm0
    0x0F, 0x10, 0x04, 0x24,             // movups xmm0,[rsp]
    0x0F, 0x10, 0x4C, 0x24, 0x10,       // movups xmm1,[rsp+10h]
    0x48, 0x83, 0xC4, 0x28,             // add rsp,28h
    0xC3,                               // ret
};

typedef __m128 (*Widen_t)(uint64_t);
typedef uint64_t (*Narrow_t)(uint64_t, uint64_t);

bool Same(Widen_t oldWiden, Widen_t newWiden, Narrow_t oldNarrow, Narrow_t newNarrow)
{
    uint64_t r = 0x9E3779B97F4A7C15ull;
    const auto next = [&r] { r ^= r << 13; r ^= r >> 7; r ^= r << 17; return r; };
    for (int i = 0; i < 100000; ++i) {
        uint64_t a = next(), b = next();
        if (i & 1) { a &= 0x01FF01FF01FF01FFull; b &= 0x00FF01FF00FF01FFull; } // near the limit
        float x[4], y[4];
        _mm_storeu_ps(x, oldWiden(a));
        _mm_storeu_ps(y, newWiden(a));
        if (memcmp(x, y, sizeof(x)) != 0 || oldNarrow(a, b) != newNarrow(a, b)) return false;
    }
    return true;
}

bool WriteCode(uintptr_t at, const uint8_t* code, size_t size)
{
    void* p = reinterpret_cast<void*>(at);
    DWORD was = 0;
    if (!VirtualProtect(p, size, PAGE_EXECUTE_READWRITE, &was)) return false;
    memcpy(p, code, size);
    VirtualProtect(p, size, was, &was);
    FlushInstructionCache(GetCurrentProcess(), p, size);
    return true;
}

const char* Fix()
{
    const SigScan::Result widen = SigScan::FindPatternInMainModule(
        "48 83 EC 18 88 4C 24 20 48 8B C1 48 C1 E8 08 45 33 C0 88 44 24 22 48 8B C1 48 C1 E9 18 88 4C 24 26 C6 44 24 21 00");
    const SigScan::Result narrow = SigScan::FindPatternInMainModule(
        "41 B9 FF 00 00 00 0F B6 C1 66 41 3B C9 4C 8B C1 41 0F 47 C1 49 C1 E8 10 88 44 24 18 66 45 3B C1");
    if (!widen.found || !narrow.found) return "[engine-skin] not as expected, left as it is";
    auto* trial = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    if (!trial) return "[engine-skin] no memory to try it, left as it is";
    memcpy(trial, kWiden, sizeof(kWiden));
    memcpy(trial + 256, kNarrow, sizeof(kNarrow));
    FlushInstructionCache(GetCurrentProcess(), trial, 4096);
    const bool same = Same(reinterpret_cast<Widen_t>(widen.address), reinterpret_cast<Widen_t>(trial),
                           reinterpret_cast<Narrow_t>(narrow.address), reinterpret_cast<Narrow_t>(trial + 256));
    VirtualFree(trial, 0, MEM_RELEASE);
    if (!same) return "[engine-skin] the new way gives other results than the old, left as it is";
    // Each of the two is good by itself, so one that cannot be written does no harm to the other.
    const bool one = WriteCode(widen.address, kWiden, sizeof(kWiden));
    const bool two = WriteCode(narrow.address, kNarrow, sizeof(kNarrow));
    return one && two ? "[engine-skin] characters' skin: two steps take a handful of instructions instead of fifty"
                      : "[engine-skin] could not be changed everywhere";
}

} // namespace

void FixEngineSkinX64() { LogFromController(Fix()); }

#endif
