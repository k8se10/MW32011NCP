// Two of the engine's fixed sizes are too small for a full scene. Both are raised before the renderer makes its buffers.
//
// 1. Corners of animated models in one picture: 147456 (R_MAX_SKINNED_CACHE_VERTICES). What does not fit any more is left
//    out: a sleeve here, a head there, another one in every picture. The number stands in four places, twice where the
//    buffers are made and twice where the engine looks whether something still fits. All four are changed, or none.
// 2. Corners of the map drawn together in one go: 1572864. When that is full the rest is drawn one by one: nothing is
//    missing, but it costs far more processor time in just those places where there is the most to draw.
//
// Found and first used by a plugin (2026-12-28); part of NCP since v0.0.8. Single player only: the places are found by
// signature, and a build of the game where one of them is missing or different is left as it is.
#include "signature_scan.h"
#if defined(_M_X64) || defined(_WIN64)

#include <windows.h>
#include <cstdint>

void LogFromController(const char* msg); // dllmain.cpp

namespace {

unsigned Read4(uintptr_t at) { return *reinterpret_cast<const unsigned*>(at); }

bool Write4(uintptr_t at, unsigned value)
{
    DWORD was = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(at), 4, PAGE_EXECUTE_READWRITE, &was)) return false;
    *reinterpret_cast<unsigned*>(at) = value;
    VirtualProtect(reinterpret_cast<void*>(at), 4, was, &was);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(at), 4);
    return true;
}

// The buffer behind "lea reg, [rip+x]" at the start of a found place: is it made already?
bool Made(uintptr_t lea) { return *reinterpret_cast<void**>(SigScan::ResolveRipRelative(lea, 7)) != nullptr; }

const char* RaiseAnimatedModels()
{
    constexpr unsigned kWas = 0x480000, kIs = 0xC00000; // bytes, 32 to a corner
    struct Spot { const char* pattern; int at; };
    static const Spot spots[4] = {
        { "BA 00 00 48 00 48 8B CB E8 ?? ?? ?? ?? 48 83 C3 18 48 83 EF 01 75 E9", 1 },
        { "48 8D 1D ?? ?? ?? ?? 48 8D 15 ?? ?? ?? ?? B9 00 00 48 00 E8 ?? ?? ?? ?? FF C7 48 89 03 48 8D 9B 80 AD 18 00", 15 },
        { "F0 0F C1 39 8D 04 17 3D 00 00 48 00 0F 87", 8 },
        { "F0 0F C1 88 D8 19 04 00 8D 04 11 3D 00 00 48 00 76", 12 },
    };
    uintptr_t found[4] = {};
    for (int i = 0; i < 4; ++i) {
        const SigScan::Result r = SigScan::FindPatternInMainModule(spots[i].pattern);
        if (!r.found || Read4(r.address + spots[i].at) != kWas) return "[engine-limits] animated models: not as expected, left as it is";
        found[i] = r.address;
    }
    if (Made(found[1])) return "[engine-limits] animated models: the buffers were made already, left as it is";
    for (int i = 0; i < 4; ++i) {
        if (Write4(found[i] + spots[i].at, kIs)) continue;
        while (i-- > 0) Write4(found[i] + spots[i].at, kWas);
        return "[engine-limits] animated models: could not be changed";
    }
    return "[engine-limits] animated models: room for 393216 corners in a picture, 147456 before";
}

const char* RaiseMapInOneGo()
{
    constexpr unsigned kCount = 0x180000, kMore = 0x600000; // corners, two bytes each
    const SigScan::Result count = SigScan::FindPatternInMainModule("48 8D 1D ?? ?? ?? ?? 48 8D 35 ?? ?? ?? ?? 48 8B 05 ?? ?? ?? ?? 89 7B F8 C7 43 FC 00 00 18 00");
    const SigScan::Result size = SigScan::FindPatternInMainModule("BA 00 00 30 00 48 89 7C 24 30 41 B9 65 00 00 00 48 89 5C 24 28");
    if (!count.found || !size.found || Read4(count.address + 27) != kCount || Read4(size.address + 1) != kCount * 2)
        return "[engine-limits] map in one go: not as expected, left as it is";
    if (Made(count.address)) return "[engine-limits] map in one go: the buffers were made already, left as it is";
    // The larger buffer first: never more in it than fits.
    if (!Write4(size.address + 1, kMore * 2)) return "[engine-limits] map in one go: could not be changed";
    if (!Write4(count.address + 27, kMore)) {
        Write4(size.address + 1, kCount * 2);
        return "[engine-limits] map in one go: could not be changed";
    }
    return "[engine-limits] map in one go: room for 6291456 corners, 1572864 before";
}

} // namespace

void RaiseEngineLimitsX64()
{
    LogFromController(RaiseAnimatedModels());
    LogFromController(RaiseMapInOneGo());
}

#endif
