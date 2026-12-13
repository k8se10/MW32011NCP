// MW32011NCP, 2026-12-08: curved surfaces (crack-free PN-triangle
// tessellation) for character and weapon models, world geometry and static
// props -- the host side of MW32011DXVK's ID3D9VkExtTessellation extension
// (dxvk/re_notes/known_issues.md issue #3).
//
// How it works. DXVK does the tessellation; this file only tells it WHICH
// draws to curve and how IW5 packs its normals:
//   - The renderer's generic draw-surf list dispatches each run of surfaces
//     through a 16-entry surfType jump table (re_notes/x64_migration/
//     renderer_end_to_end.md 8.1/8.2). Entry 7 is SF_XMODEL_RIGID and entry 8
//     SF_XMODEL_SKINNED -- the character, weapon and viewmodel draws. Both are
//     plain two-argument functions (context*, draw-surf iterator*), standard
//     x64 convention, so ordinary MinHook detours wrap them.
//   - Each detour sets a tessellation descriptor, runs the original, and
//     clears it. Every pass of these models goes through the same functions
//     (depth prepass, shadow maps, lit pass), so all passes see the same
//     curved geometry and depth stays consistent between them.
//   - World geometry and static props have their own draw-list sources
//     (renderer_end_to_end.md 8.1) with their own drawers, all the same
//     (context*, iterator*) shape: list 3 (BSP from the static world VB),
//     lists 4/5 (the static-model cache) and list 6 (rigid static models
//     from their own XSurface buffers). Those drawers are wrapped the same
//     way, gated on [Video] CurvedSurfacesWorld. List 1 (BSP through a
//     per-frame dynamic index buffer) and list 7 (skinned static models in a
//     dynamic ring VB) are not hooked: their buffers change every frame.
//   - Every draw asks for CRACK-FREE curves (PN-AEN, 9-point patches built
//     once per draw range by DXVK from the static buffers): where a triangle
//     and its neighbour have different normals on a shared edge (a hard edge
//     split for shading, a seam), both bend that edge identically, so no
//     gaps open, and a hard edge whose faces carry face normals stays
//     straight. That is what keeps boxes and walls flat while pillars,
//     arches and pipes round off. Draws DXVK can't patch (dynamic buffers)
//     fall back to plain per-triangle curves for models and stay flat for
//     the world.
//   - IW5's model AND world vertex shaders decode the packed normal as
//     mad r0, v3, (1/127,1/127,1/127,1/255), (-1,-1,-1,192/255); r0.xyz *= r0.w
//     (issue #3's IW5 findings; the world vs_lm_* shaders carry the same
//     constants). v3 is D3DDECLTYPE_UBYTE4 (raw 0-255), which the descriptor
//     also states, so DXVK skips any draw whose NORMAL0 has another type.
//
// Gates: GraphicsApi=Vulkan on iw5sp.exe (the only place DXVK is loaded at
// all), a DXVK build that answers QueryInterface for the extension (only
// MW32011DXVK does; stock DXVK and native D3D9 fail it, and then nothing here
// is installed), and [Video] CurvedSurfaces=1, read on every run so it
// hot-reloads. The hooks are only installed once the extension is present.
//
// Addresses: the jump table is read from the LEA in the generic list's draw
// function, found by signature (project rule: x64 is sig-scan only, data
// tables included). Each table entry is then checked against a few of its
// own prologue bytes before hooking. The world/static drawers are found by
// their own signatures; the two static-model-cache drawers are byte-identical
// apart from their call targets, so that signature must match exactly twice.

#if defined(_M_X64) || defined(_WIN64)

#include <windows.h>
#include <cstdio>
#include <cstring>
#include "signature_scan.h"
#include "game_exe_detect.h"
#include "mod_config.h"
#include "dxvk_interop_x64.h"
#include "../third_party/minhook/include/MinHook.h"

extern void LogFromController(const char* msg); // dllmain.cpp

namespace {

using SurfTypeDrawFn = void (*)(void* context, void* drawSurfIter);

SurfTypeDrawFn g_origRigidX64 = nullptr;   // surfType 7, SF_XMODEL_RIGID
SurfTypeDrawFn g_origSkinnedX64 = nullptr; // surfType 8, SF_XMODEL_SKINNED
SurfTypeDrawFn g_origWorldBspX64 = nullptr;        // list 3 drawer, BSP from the static world VB
SurfTypeDrawFn g_origSmodelCacheX64[2] = { };      // lists 4/5 drawers, static-model cache
SurfTypeDrawFn g_origSmodelRigidX64 = nullptr;     // list 6 drawer, rigid static models
bool g_hooksInstalledX64 = false;
bool g_hookInstallAttemptedX64 = false;

// Raw, non-owning: QueryInterface then Release right away, so this file never
// keeps the device alive. Its lifetime is the device's; it is replaced on every
// CreateDevice (device recreation on a display-mode change), and no draw runs
// between the old device's destruction and the new one's creation.
ID3D9VkExtTessellationX64* volatile g_tessExtX64 = nullptr;

volatile LONG g_runsTessellatedX64 = 0;
volatile LONG g_worldRunsTessellatedX64 = 0;

constexpr INT kD3DDeclTypeUByte4 = 5; // D3DDECLTYPE_UBYTE4

// Drawer signatures (2026-09-03 build addresses for reference only).
// List 3 drawer 0x140199080: shared prologue with lists 4/5, then
//   mov rax,[rbx+170h]; test byte ptr [rax+8],20h  (world vertex format pick)
#define NCP_TESS_DRAWER_PROLOGUE \
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 40 48 8B D9 0F 29 74 24 30 " \
    "0F 10 31 48 8D 4C 24 20 48 8B F2 0F 29 74 24 20 E8 ?? ?? ?? ?? 8B 6B 18 48 8D 15 ?? ?? ?? ?? " \
    "66 48 0F 7E F7 48 39 97 78 17 00 00 74 0F 48 8B CF 48 89 97 78 17 00 00 E8 ?? ?? ?? ?? " \
    "33 D2 48 8B CF E8 ?? ?? ?? ?? 66 0F 6F C6 66 0F 73 D8 08 66 48 0F 7E C3 "
constexpr const char* kWorldBspDrawerSig =
    NCP_TESS_DRAWER_PROLOGUE "48 8B 83 70 01 00 00 F6 40 08 20";
// Lists 4/5 drawers 0x1401993e0/0x1401994c0: same prologue, then
//   mov rcx,rbx; mov dword ptr [rbx+120h],0Fh  (VERTDECL_STATICMODELCACHE)
constexpr const char* kSmodelCacheDrawerSig =
    NCP_TESS_DRAWER_PROLOGUE "48 8B CB C7 83 20 01 00 00 0F 00 00 00";
// List 6 drawer 0x1401995a0: ... mov qword ptr [rbx+1778h],3 (own XSurface streams)
constexpr const char* kSmodelRigidDrawerSig =
    "48 8B C4 48 89 58 08 48 89 68 10 48 89 70 18 48 89 78 20 41 56 48 83 EC 40 48 8B 71 10 "
    "48 8B FA 44 8B 71 18 0F 29 70 E8 0F 10 31 48 8D 48 D8 0F 29 70 D8 E8 ?? ?? ?? ?? "
    "66 48 0F 7E F3 33 D2 48 8B CB 48 C7 83 78 17 00 00 03 00 00 00";
#undef NCP_TESS_DRAWER_PROLOGUE

// Generic draw-surf list draw function (0x140184c20 in the 2026-09-03 build):
//   mov rax,[rbx]; lea rsi,[surfTypeTable]; mov [rbx+10h],rax; mov rdx,rbx;
//   mov rcx,rdi; mov r8,[rax]; shr r8,35h; and r8d,0Fh; call [rsi+r8*8]
// The surfType is bits 53-56 of the 64-bit draw-surf key.
constexpr const char* kSurfTypeDispatchSig =
    "48 8B 03 48 8D 35 ?? ?? ?? ?? 48 89 43 10 48 8B D3 48 8B CF 4C 8B 00 "
    "49 C1 E8 35 41 83 E0 0F 42 FF 14 C6";
constexpr size_t kLeaOffset = 3;
constexpr size_t kLeaLength = 7;

// Prologue bytes used to confirm each entry is the function we expect.
// Rigid (0x140199890) +0x1C: mov eax,[rcx+18h]; mov rsi,rcx; mov rbx,[rdx]
const unsigned char kRigidCheck[] = { 0x8B, 0x41, 0x18, 0x48, 0x8B, 0xF1, 0x48, 0x8B, 0x1A };
constexpr size_t kRigidCheckOffset = 0x1C;
// Skinned (0x140199a70) +0x18: mov rdi,[rcx+10h]; mov r15,rdx; mov ebx,[rcx+18h]
const unsigned char kSkinnedCheck[] = { 0x48, 0x8B, 0x79, 0x10, 0x4C, 0x8B, 0xFA, 0x8B, 0x59, 0x18 };
constexpr size_t kSkinnedCheckOffset = 0x18;

bool InMainModule(uintptr_t addr)
{
    const auto base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    if (!base) return false;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    return addr >= base && addr < base + nt->OptionalHeader.SizeOfImage;
}

bool BytesMatch(uintptr_t addr, const unsigned char* expected, size_t n)
{
    __try {
        return memcmp(reinterpret_cast<const void*>(addr), expected, n) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void RunWithTessellation(SurfTypeDrawFn original, void* context, void* iter, bool world)
{
    ID3D9VkExtTessellationX64* ext = g_tessExtX64;
    if (!ext || !g_modConfig.curvedSurfacesEnabled || (world && !g_modConfig.curvedSurfacesWorld)) {
        original(context, iter);
        return;
    }

    D3D9VkExtTessellationDescX64 desc = {};
    desc.Size = sizeof(desc);
    desc.NormalScale[0] = desc.NormalScale[1] = desc.NormalScale[2] = 1.0f / 127.0f;
    desc.NormalScale[3] = 1.0f / 255.0f;
    desc.NormalBias[0] = desc.NormalBias[1] = desc.NormalBias[2] = -1.0f;
    desc.NormalBias[3] = 192.0f / 255.0f;
    desc.NormalMultiplyByW = TRUE;
    desc.Strength = g_modConfig.curvedSurfacesStrength;
    desc.MaxFactor = static_cast<float>(g_modConfig.curvedSurfacesMaxDetail);
    desc.SegmentsPerNdc = 60.0f; // ~1 segment per 1.7% of screen height
    desc.Flags = D3D9VK_TESS_FLAG_CRACK_FREE_X64;
    // Models (skinned ones may use dynamic buffers) keep plain curves when
    // DXVK can't patch them; the world stays flat rather than risk cracks.
    if (!world)
        desc.Flags |= D3D9VK_TESS_FLAG_FALLBACK_TO_PLAIN_X64;
    desc.NormalDeclType = kD3DDeclTypeUByte4;
    desc.MaxTrianglesPerFrame = static_cast<UINT>(g_modConfig.curvedSurfacesFrameBudget) * 1000u;

    if (FAILED(ext->SetDrawTessellation(&desc))) {
        original(context, iter);
        return;
    }
    original(context, iter);
    ext->SetDrawTessellation(nullptr);

    if (world) {
        if (InterlockedIncrement(&g_worldRunsTessellatedX64) == 1)
            LogFromController("[tessellation] first world/static-prop draw run sent through curved-surface tessellation");
    } else if (InterlockedIncrement(&g_runsTessellatedX64) == 1) {
        LogFromController("[tessellation] first character/weapon draw run sent through curved-surface tessellation");
    }
}

void Hook_SurfTypeRigidX64(void* context, void* iter)   { RunWithTessellation(g_origRigidX64, context, iter, false); }
void Hook_SurfTypeSkinnedX64(void* context, void* iter) { RunWithTessellation(g_origSkinnedX64, context, iter, false); }
void Hook_WorldBspDrawerX64(void* context, void* iter)  { RunWithTessellation(g_origWorldBspX64, context, iter, true); }
void Hook_SmodelCacheDrawer0X64(void* context, void* iter) { RunWithTessellation(g_origSmodelCacheX64[0], context, iter, true); }
void Hook_SmodelCacheDrawer1X64(void* context, void* iter) { RunWithTessellation(g_origSmodelCacheX64[1], context, iter, true); }
void Hook_SmodelRigidDrawerX64(void* context, void* iter)  { RunWithTessellation(g_origSmodelRigidX64, context, iter, true); }

bool HookOneDrawerX64(uintptr_t target, void* detour, SurfTypeDrawFn* original, const char* name)
{
    char buf[200];
    MH_STATUS st = MH_CreateHook(reinterpret_cast<void*>(target), detour, reinterpret_cast<void**>(original));
    if (st == MH_OK) {
        st = MH_EnableHook(reinterpret_cast<void*>(target));
        if (st != MH_OK)
            MH_RemoveHook(reinterpret_cast<void*>(target));
    }
    sprintf_s(buf, "[tessellation] %s drawer @ %p: %s (MH %d)", name, reinterpret_cast<void*>(target),
        st == MH_OK ? "hooked" : "NOT hooked", st);
    LogFromController(buf);
    if (st != MH_OK)
        *original = nullptr;
    return st == MH_OK;
}

// World and static-prop drawers. Each is optional: a missing signature only
// loses that list, never the model hooks.
void InstallWorldDrawerHooksX64()
{
    SigScan::Result world = SigScan::FindPatternInMainModule(kWorldBspDrawerSig);
    if (world.found && InMainModule(world.address))
        HookOneDrawerX64(world.address, reinterpret_cast<void*>(&Hook_WorldBspDrawerX64), &g_origWorldBspX64, "world BSP (list 3)");
    else
        LogFromController("[tessellation] world BSP drawer signature NOT found -- world geometry stays flat");

    SigScan::Result cache0 = SigScan::FindPatternInMainModule(kSmodelCacheDrawerSig, 2);
    SigScan::Result cache1;
    if (cache0.found) {
        // FindPattern returns the first of the two; scan past it for the second
        const auto base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
        const uintptr_t end = base + nt->OptionalHeader.SizeOfImage;
        cache1 = SigScan::FindPattern(kSmodelCacheDrawerSig, cache0.address + 1, end - (cache0.address + 1), 1);
    }
    if (cache0.found && cache1.found && cache0.address != cache1.address &&
        InMainModule(cache0.address) && InMainModule(cache1.address)) {
        HookOneDrawerX64(cache0.address, reinterpret_cast<void*>(&Hook_SmodelCacheDrawer0X64), &g_origSmodelCacheX64[0], "static-model cache (list 4)");
        HookOneDrawerX64(cache1.address, reinterpret_cast<void*>(&Hook_SmodelCacheDrawer1X64), &g_origSmodelCacheX64[1], "static-model cache (list 5)");
    } else {
        LogFromController("[tessellation] static-model cache drawer signatures NOT found as a pair -- cached static props stay flat");
    }

    SigScan::Result rigid = SigScan::FindPatternInMainModule(kSmodelRigidDrawerSig);
    if (rigid.found && InMainModule(rigid.address))
        HookOneDrawerX64(rigid.address, reinterpret_cast<void*>(&Hook_SmodelRigidDrawerX64), &g_origSmodelRigidX64, "rigid static model (list 6)");
    else
        LogFromController("[tessellation] rigid static model drawer signature NOT found -- those props stay flat");
}

bool InstallSurfTypeHooksX64()
{
    char buf[256];
    SigScan::Result r = SigScan::FindPatternInMainModule(kSurfTypeDispatchSig);
    if (!r.found) {
        LogFromController("[tessellation] surfType dispatch signature NOT found -- curved surfaces unavailable");
        return false;
    }
    const uintptr_t table = SigScan::ResolveRipRelative(r.address + kLeaOffset, kLeaLength);
    if (!InMainModule(table)) {
        sprintf_s(buf, "[tessellation] surfType table %p is outside the game module -- not hooking", reinterpret_cast<void*>(table));
        LogFromController(buf);
        return false;
    }
    const uintptr_t rigid = reinterpret_cast<const uintptr_t*>(table)[7];
    const uintptr_t skinned = reinterpret_cast<const uintptr_t*>(table)[8];
    const bool rigidOk = InMainModule(rigid) && BytesMatch(rigid + kRigidCheckOffset, kRigidCheck, sizeof(kRigidCheck));
    const bool skinnedOk = InMainModule(skinned) && BytesMatch(skinned + kSkinnedCheckOffset, kSkinnedCheck, sizeof(kSkinnedCheck));
    sprintf_s(buf, "[tessellation] surfType table @ %p: rigid=%p (%s) skinned=%p (%s)",
        reinterpret_cast<void*>(table), reinterpret_cast<void*>(rigid), rigidOk ? "ok" : "MISMATCH",
        reinterpret_cast<void*>(skinned), skinnedOk ? "ok" : "MISMATCH");
    LogFromController(buf);
    if (!rigidOk || !skinnedOk || rigid == skinned)
        return false;

    MH_STATUS s1 = MH_CreateHook(reinterpret_cast<void*>(rigid), reinterpret_cast<void*>(&Hook_SurfTypeRigidX64),
        reinterpret_cast<void**>(&g_origRigidX64));
    MH_STATUS s2 = (s1 == MH_OK)
        ? MH_CreateHook(reinterpret_cast<void*>(skinned), reinterpret_cast<void*>(&Hook_SurfTypeSkinnedX64),
              reinterpret_cast<void**>(&g_origSkinnedX64))
        : MH_UNKNOWN;
    if (s1 != MH_OK || s2 != MH_OK) {
        if (s1 == MH_OK) MH_RemoveHook(reinterpret_cast<void*>(rigid));
        sprintf_s(buf, "[tessellation] MH_CreateHook failed (rigid=%d skinned=%d) -- not hooking", s1, s2);
        LogFromController(buf);
        return false;
    }
    MH_STATUS e1 = MH_EnableHook(reinterpret_cast<void*>(rigid));
    MH_STATUS e2 = MH_EnableHook(reinterpret_cast<void*>(skinned));
    if (e1 != MH_OK || e2 != MH_OK) {
        MH_RemoveHook(reinterpret_cast<void*>(rigid));
        MH_RemoveHook(reinterpret_cast<void*>(skinned));
        sprintf_s(buf, "[tessellation] MH_EnableHook failed (rigid=%d skinned=%d) -- hooks removed", e1, e2);
        LogFromController(buf);
        return false;
    }
    LogFromController("[tessellation] rigid/skinned XModel surface hooks installed");
    return true;
}

} // namespace

// Called after every successful IDirect3D9::CreateDevice (d3d9_hook.cpp).
extern "C" void InitTessellationForDeviceX64(IUnknown* d3d9Device)
{
    g_tessExtX64 = nullptr;
    if (!d3d9Device || g_modConfig.graphicsApi != GraphicsApi::Vulkan ||
        GetDetectedGameExecutable() != GameExecutable::SP)
        return;

    ID3D9VkExtTessellationX64* ext = nullptr;
    HRESULT hr = d3d9Device->QueryInterface(IID_ID3D9VkExtTessellation_X64, reinterpret_cast<void**>(&ext));
    if (FAILED(hr) || !ext) {
        LogFromController("[tessellation] this DXVK build has no tessellation extension -- CurvedSurfaces does nothing");
        return;
    }
    const BOOL supported = ext->IsTessellationSupported();
    ext->Release(); // see g_tessExtX64's comment: non-owning on purpose
    if (!supported) {
        LogFromController("[tessellation] GPU/driver reports no tessellation shader support -- CurvedSurfaces does nothing");
        return;
    }

    if (!g_hookInstallAttemptedX64) {
        g_hookInstallAttemptedX64 = true;
        g_hooksInstalledX64 = InstallSurfTypeHooksX64();
        if (g_hooksInstalledX64)
            InstallWorldDrawerHooksX64();
    }
    if (!g_hooksInstalledX64)
        return;

    g_tessExtX64 = ext;
    char buf[200];
    sprintf_s(buf, "[tessellation] ready (CurvedSurfaces=%d, World=%d, Strength=%.2f, MaxDetail=%d)",
        g_modConfig.curvedSurfacesEnabled ? 1 : 0, g_modConfig.curvedSurfacesWorld ? 1 : 0,
        g_modConfig.curvedSurfacesStrength, g_modConfig.curvedSurfacesMaxDetail);
    LogFromController(buf);
}

#endif
