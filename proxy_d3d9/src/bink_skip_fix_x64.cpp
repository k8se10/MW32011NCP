// Known issue #32: the game crashed in its video player (bink2w64.dll+0x3f5dd) now and then while it started.
//
// The engine gives the player its picture memory only for as long as one frame is decoded: it locks the video's textures,
// calls BinkDoFrame, unlocks them and clears the pointers. When it skips ahead in a video it calls BinkGoto without any of
// that. Mostly nothing is decoded then. But in a video with sound, when the frame wanted is less than a second ahead of the
// one playing, BinkGoto plays its way there, with every picture pointer null. The intro is told to skip to frame 350 once the
// menu has loaded, so a start that took between 10.7 and 11.7 seconds crashed (tools/bink_skip_test shows it on the
// game's own files: frames 320 to 349, every time).
//
// The fix: the same textures are locked around BinkGoto as well, the way the engine does it for a frame.
#include <windows.h>
#include <d3d9.h>

#include <cstddef>
#include <cstdio>

#include "MinHook.h"
#include "game_exe_detect.h"

void LogFromController(const char* msg);

namespace {

struct Plane { int allocate; void* buffer; unsigned pitch; };
struct Buffers { int frames; unsigned width, height, chromaWidth, chromaHeight, current; Plane planes[2][4]; }; // BINKFRAMEBUFFERS
static_assert(sizeof(Plane) == 24 && offsetof(Buffers, planes) == 24);

using RegisterFn = void (*)(void* bink, Buffers* buffers);
using GotoFn = void (*)(void* bink, unsigned frame, int flags);
RegisterFn g_realRegister = nullptr;
GotoFn g_realGoto = nullptr;
void* g_bink = nullptr; // the video the engine registered its buffers for; both calls come from its one video thread
Buffers* g_buffers = nullptr;

// The engine keeps the textures right before the buffers: for each frame four of them (Y, Cr, Cb, alpha or none), 0x30 apart.
IDirect3DTexture9* TextureOf(int frame, int plane)
{
    return *reinterpret_cast<IDirect3DTexture9**>(reinterpret_cast<char*>(g_buffers) - 0x50 + frame * 0x30 + plane * 8);
}

void Hook_Register(void* bink, Buffers* buffers)
{
    g_realRegister(bink, buffers);
    g_bink = bink;
    g_buffers = buffers;
}

// Whether these are the engine's textures for this video, before anything is written to them.
bool Fits(IDirect3DTexture9* texture, bool chroma)
{
    D3DSURFACE_DESC d = {};
    return texture && SUCCEEDED(texture->GetLevelDesc(0, &d)) && d.Format == D3DFMT_L8 &&
           d.Width >= (chroma ? g_buffers->chromaWidth : g_buffers->width) && d.Height >= (chroma ? g_buffers->chromaHeight : g_buffers->height);
}

void Hook_Goto(void* bink, unsigned frame, int flags)
{
    IDirect3DTexture9* locked[8] = {};
    Plane* planes[8] = {};
    int count = 0;
    bool all = bink && bink == g_bink && g_buffers && g_buffers->frames > 0 && g_buffers->frames <= 2;
    for (int f = 0; all && f < g_buffers->frames; ++f) {
        for (int p = 0; all && p < 4; ++p) {
            Plane& plane = g_buffers->planes[f][p];
            if (!plane.allocate || plane.buffer) continue; // no such plane, or it has its memory already
            IDirect3DTexture9* texture = TextureOf(f, p);
            D3DLOCKED_RECT r = {};
            all = Fits(texture, p == 1 || p == 2) && SUCCEEDED(texture->LockRect(0, &r, nullptr, 0)); // all of it changed: uploaded whole with the next frame
            if (!all) break;
            plane.buffer = r.pBits;
            plane.pitch = static_cast<unsigned>(r.Pitch);
            locked[count] = texture;
            planes[count++] = &plane;
        }
    }
    g_realGoto(bink, frame, flags);
    for (int i = 0; i < count; ++i) {
        planes[i]->buffer = nullptr;
        locked[i]->UnlockRect(0);
    }
    static bool said = false;
    if (!said) {
        said = true;
        char line[160];
        sprintf_s(line, "[bink-skip] skip to frame %u of a video, with %d of its pictures locked%s", frame, count, all ? "" : " (not all could be)");
        LogFromController(line);
    }
}

} // namespace

void InstallBinkSkipFixX64()
{
    if (GetDetectedGameExecutable() != GameExecutable::SP) return; // read and tested there only
    HMODULE bink = GetModuleHandleA("bink2w64.dll");
    void* reg = bink ? reinterpret_cast<void*>(GetProcAddress(bink, "BinkRegisterFrameBuffers")) : nullptr;
    void* go = bink ? reinterpret_cast<void*>(GetProcAddress(bink, "BinkGoto")) : nullptr;
    const bool ok = reg && go && MH_CreateHook(reg, reinterpret_cast<void*>(&Hook_Register), reinterpret_cast<void**>(&g_realRegister)) == MH_OK &&
                    MH_CreateHook(go, reinterpret_cast<void*>(&Hook_Goto), reinterpret_cast<void**>(&g_realGoto)) == MH_OK &&
                    MH_EnableHook(reg) == MH_OK && MH_EnableHook(go) == MH_OK;
    LogFromController(ok ? "[bink-skip] installed" : "[bink-skip] not installed: the video player's functions were not found");
}
