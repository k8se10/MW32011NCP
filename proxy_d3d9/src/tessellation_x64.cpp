// MW32011NCP, 2026-12-08: curved surfaces (PN-triangle tessellation) for
// character and weapon models -- the host side of MW32011DXVK's
// ID3D9VkExtTessellation extension (dxvk/re_notes/known_issues.md issue #3).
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
//   - World geometry, static models (lists 3-7) and everything else never
//     pass through these two entries and stay untouched: PN triangles round
//     boxy geometry into blobs (issue #3).
//   - IW5's model vertex shaders decode the packed normal as
//     mad r0, v3, (1/127,1/127,1/127,1/255), (-1,-1,-1,192/255); r0.xyz *= r0.w
//     (issue #3's IW5 findings). The descriptor passes exactly that decode.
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
// own prologue bytes before hooking.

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
bool g_hooksInstalledX64 = false;
bool g_hookInstallAttemptedX64 = false;

// Raw, non-owning: QueryInterface then Release right away, so this file never
// keeps the device alive. Its lifetime is the device's; it is replaced on every
// CreateDevice (device recreation on a display-mode change), and no draw runs
// between the old device's destruction and the new one's creation.
ID3D9VkExtTessellationX64* volatile g_tessExtX64 = nullptr;

volatile LONG g_runsTessellatedX64 = 0;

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

void RunWithTessellation(SurfTypeDrawFn original, void* context, void* iter)
{
    ID3D9VkExtTessellationX64* ext = g_tessExtX64;
    if (!ext || !g_modConfig.curvedSurfacesEnabled) {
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

    if (FAILED(ext->SetDrawTessellation(&desc))) {
        original(context, iter);
        return;
    }
    original(context, iter);
    ext->SetDrawTessellation(nullptr);

    if (InterlockedIncrement(&g_runsTessellatedX64) == 1)
        LogFromController("[tessellation] first character/weapon draw run sent through curved-surface tessellation");
}

void Hook_SurfTypeRigidX64(void* context, void* iter)   { RunWithTessellation(g_origRigidX64, context, iter); }
void Hook_SurfTypeSkinnedX64(void* context, void* iter) { RunWithTessellation(g_origSkinnedX64, context, iter); }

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
    }
    if (!g_hooksInstalledX64)
        return;

    g_tessExtX64 = ext;
    char buf[160];
    sprintf_s(buf, "[tessellation] ready (CurvedSurfaces=%d, Strength=%.2f, MaxDetail=%d)",
        g_modConfig.curvedSurfacesEnabled ? 1 : 0, g_modConfig.curvedSurfacesStrength,
        g_modConfig.curvedSurfacesMaxDetail);
    LogFromController(buf);
}

#endif
