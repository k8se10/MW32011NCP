// render_loop_diag_x64.cpp -- 2026-12-07, known_issues_x64.md issue #4.
//
// Issue #4's pause-cost finding: a paused frame runs the whole per-light
// shadow loop twice, gameplay once. The render backend loop (FUN_14018a5a0)
// calls the frame renderer FUN_14018a240 from exactly three sites:
//   1. after FUN_140249f50() != 0 (the normal path),
//   2. inside `if (DAT_1418854d0 != 0)` -- the "remote screen update"
//      nesting count (the IW R_BeginRemoteScreenUpdate/R_EndRemoteScreenUpdate
//      pair: Begin = FUN_1401d2c50, End = FUN_1401d2d40), which the engine
//      holds while the main thread is blocked so the screen keeps drawing,
//   3. unconditionally at the loop's tail.
// Static RE can't tell which one produces the second pass while paused, or
// which of Begin's 32 callers is active then. This diagnostic answers both at
// runtime: it hooks FUN_14018a240 and Begin (log-and-call-through, zero
// behavior change), buckets each call by its real return address (no
// hardcoded addresses -- each distinct return address is logged once as an
// RVA the first time it's seen), and hands per-frame counts to the
// [x64-renderview-rate] line (overlay_hud.cpp).

#include <windows.h>
#include <intrin.h>
#include <cstdio>
#include "../third_party/minhook/include/MinHook.h"
#include "signature_scan.h"

extern void LogFromController(const char* msg);

namespace {

// FUN_14018a240 prologue: mov [rsp+8],rbx; push rdi; sub rsp,30h; mov rbx,rcx;
// mov dword [rip+X],1; call Y; xor edi,edi; test al,al; jnz +24h
constexpr const char* kRenderFrameSignature =
    "48 89 5C 24 08 57 48 83 EC 30 48 8B D9 C7 05 ?? ?? ?? ?? 01 00 00 00 E8 ?? ?? ?? ?? 33 FF 84 C0 75 24";
// FUN_1401d2c50 (Begin): sub rsp,28h; call X; test al,al; jz +3Ch; cmp byte [rip+Y],0;
// jz +33h; mov eax,[rip+Z]; test eax,eax; mov eax,[rip+Z]; jz +0Dh; inc eax
constexpr const char* kBeginRemoteUpdateSignature =
    "48 83 EC 28 E8 ?? ?? ?? ?? 84 C0 74 3C 80 3D ?? ?? ?? ?? 00 74 33 8B 05 ?? ?? ?? ?? 85 C0 "
    "8B 05 ?? ?? ?? ?? 74 0D FF C0";

using RenderFrameFn = void(__fastcall*)(void*);
using BeginRemoteFn = void(__fastcall*)();
RenderFrameFn g_realRenderFrame = nullptr;
BeginRemoteFn g_realBeginRemote = nullptr;
uintptr_t g_moduleBase = 0;

constexpr int kSlots = 8;
struct RaTable {
    volatile LONG64 ra[kSlots] = {};
    volatile LONG count[kSlots] = {};
    volatile LONG overflow = 0;
    const char* tag = "";
};
RaTable g_frameSites;
RaTable g_beginCallers;

void Record(RaTable& t, uintptr_t ra)
{
    for (int i = 0; i < kSlots; ++i) {
        LONG64 cur = t.ra[i];
        if (cur == static_cast<LONG64>(ra)) { InterlockedIncrement(&t.count[i]); return; }
        if (cur == 0) {
            if (InterlockedCompareExchange64(&t.ra[i], static_cast<LONG64>(ra), 0) == 0) {
                InterlockedIncrement(&t.count[i]);
                char buf[160];
                sprintf_s(buf, "[x64-renderloop-diag] new %s slot %d: return RVA 0x%llX", t.tag, i,
                          static_cast<unsigned long long>(ra - g_moduleBase));
                LogFromController(buf);
                return;
            }
            if (t.ra[i] == static_cast<LONG64>(ra)) { InterlockedIncrement(&t.count[i]); return; }
        }
    }
    InterlockedIncrement(&t.overflow);
}

void __fastcall Hook_RenderFrame(void* frame)
{
    Record(g_frameSites, reinterpret_cast<uintptr_t>(_ReturnAddress()));
    g_realRenderFrame(frame);
}

void __fastcall Hook_BeginRemoteUpdate()
{
    Record(g_beginCallers, reinterpret_cast<uintptr_t>(_ReturnAddress()));
    g_realBeginRemote();
}

bool InstallOne(const char* sig, void* detour, void** original, const char* what)
{
    SigScan::Result r = SigScan::FindPatternInMainModule(sig);
    char buf[200];
    if (!r.found) {
        sprintf_s(buf, "[x64-renderloop-diag] %s signature did not resolve -- not hooked", what);
        LogFromController(buf);
        return false;
    }
    void* target = reinterpret_cast<void*>(r.address);
    MH_STATUS s = MH_CreateHook(target, detour, original);
    if (s == MH_OK) s = MH_EnableHook(target);
    sprintf_s(buf, "[x64-renderloop-diag] %s @ RVA 0x%llX: %s (status=%d)", what,
              static_cast<unsigned long long>(r.address - g_moduleBase), s == MH_OK ? "hooked" : "FAILED",
              static_cast<int>(s));
    LogFromController(buf);
    return s == MH_OK;
}

// Appends " slot:count" pairs for every used slot, then zeroes the counts.
int AppendAndReset(RaTable& t, char* out, size_t outSize)
{
    int w = 0;
    for (int i = 0; i < kSlots && t.ra[i] != 0; ++i) {
        LONG c = InterlockedExchange(&t.count[i], 0);
        int n = sprintf_s(out + w, outSize - w, "%s%d:%ld", w ? "," : "", i, c);
        if (n < 0) break;
        w += n;
    }
    LONG ov = InterlockedExchange(&t.overflow, 0);
    if (ov) {
        int n = sprintf_s(out + w, outSize - w, "%sov:%ld", w ? "," : "", ov);
        if (n > 0) w += n;
    }
    if (w == 0 && outSize > 1) { out[0] = '-'; out[1] = '\0'; w = 1; }
    return w;
}

} // namespace

// SP only (called from the SP gameplay-hook installer). Diagnostic, no behavior change.
void InstallRenderLoopDiagX64()
{
    static bool installed = false;
    if (installed) return;
    installed = true;
    g_moduleBase = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    g_frameSites.tag = "render-frame call site";
    g_beginCallers.tag = "BeginRemoteScreenUpdate caller";
    // Two independent read-only counters: one failing does not affect the other.
    InstallOne(kRenderFrameSignature, reinterpret_cast<void*>(&Hook_RenderFrame),
               reinterpret_cast<void**>(&g_realRenderFrame), "render frame FUN_14018a240");
    InstallOne(kBeginRemoteUpdateSignature, reinterpret_cast<void*>(&Hook_BeginRemoteUpdate),
               reinterpret_cast<void**>(&g_realBeginRemote), "BeginRemoteScreenUpdate FUN_1401d2c50");
}

// Called once per logged [x64-renderview-rate] line. Counts cover everything since
// the previous call (so between two logged lines, not exactly one frame -- the rate
// line logs every 30th frame plus every slow frame).
void FormatAndResetRenderLoopDiagX64(char* out, size_t outSize)
{
    char sites[160], begins[160];
    AppendAndReset(g_frameSites, sites, sizeof(sites));
    AppendAndReset(g_beginCallers, begins, sizeof(begins));
    sprintf_s(out, outSize, " frameSites=%s beginCallers=%s", sites, begins);
}
