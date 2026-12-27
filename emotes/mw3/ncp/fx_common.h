// Small helpers shared by the visual example plugins: runtime shader compile, a full-screen pass over the finished
// frame, and the resource handling a plugin needs to survive a video-mode change.
#pragma once
#include <windows.h>
#include <d3d9.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <string.h>
#include "mw3ncp_plugin_api.h"
#include "mw3ncp_core_api.h"

namespace fx {

template <typename T> inline void SafeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

inline IDirect3DPixelShader9* CompilePs(const MW3NCP_PluginAPI* api, IDirect3DDevice9* dev, const char* source,
                                        const char* entry)
{
    typedef HRESULT(WINAPI * Compile_t)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, LPCSTR, LPCSTR,
                                        UINT, UINT, ID3DBlob**, ID3DBlob**);
    static Compile_t compile = nullptr;
    if (!compile) {
        HMODULE m = LoadLibraryA("d3dcompiler_47.dll");
        if (m) compile = reinterpret_cast<Compile_t>(GetProcAddress(m, "D3DCompile"));
        if (!compile) { api->Log("[fx] d3dcompiler_47.dll is not available"); return nullptr; }
    }
    ID3DBlob* code = nullptr;
    ID3DBlob* errors = nullptr;
    // ps_2_b: the newest profile that works with a pre-transformed (screen space) quad and no vertex shader.
    HRESULT hr = compile(source, strlen(source), "fx", nullptr, nullptr, entry, "ps_2_b",
                         D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors);
    IDirect3DPixelShader9* shader = nullptr;
    if (SUCCEEDED(hr)) hr = dev->CreatePixelShader(static_cast<const DWORD*>(code->GetBufferPointer()), &shader);
    if (FAILED(hr)) {
        char line[1024];
        sprintf_s(line, sizeof(line), "[fx] shader %s failed, hr=0x%08lX: %.900s", entry, hr,
                  errors ? static_cast<const char*>(errors->GetBufferPointer()) : "");
        api->Log(line);
    }
    SafeRelease(code);
    SafeRelease(errors);
    return shader;
}

// Everything a plugin holds on the device. Release() is what the device-reset callback calls.
struct Frame {
    IDirect3DDevice9* device = nullptr;
    IDirect3DStateBlock9* state = nullptr;
    IDirect3DTexture9* scene = nullptr; // copy of the finished frame
    UINT width = 0, height = 0;

    void Release()
    {
        SafeRelease(state);
        SafeRelease(scene);
        width = height = 0;
        device = nullptr;
    }

    // Makes the state block and, when wantCopies, the scene copy match the current render target.
    bool Ensure(IDirect3DDevice9* dev, IDirect3DSurface9* target, bool wantCopies)
    {
        D3DSURFACE_DESC d = {};
        if (FAILED(target->GetDesc(&d))) return false;
        if (dev != device || d.Width != width || d.Height != height) {
            Release();
            device = dev;
            width = d.Width;
            height = d.Height;
        }
        if (!state && FAILED(dev->CreateStateBlock(D3DSBT_ALL, &state))) return false;
        if (!wantCopies) return true;
        return scene || SUCCEEDED(dev->CreateTexture(width, height, 1, D3DUSAGE_RENDERTARGET, d.Format,
                                                     D3DPOOL_DEFAULT, &scene, nullptr));
    }
};

inline bool Copy(IDirect3DDevice9* dev, IDirect3DSurface9* from, IDirect3DTexture9* to)
{
    IDirect3DSurface9* surface = nullptr;
    if (FAILED(to->GetSurfaceLevel(0, &surface))) return false;
    const HRESULT hr = dev->StretchRect(from, nullptr, surface, nullptr, D3DTEXF_NONE);
    surface->Release();
    return SUCCEEDED(hr);
}

// The render states a 2D pass needs. Call between state->Capture() and state->Apply().
inline void Set2DStates(IDirect3DDevice9* dev, UINT width, UINT height, bool blend)
{
    const D3DVIEWPORT9 vp = { 0, 0, width, height, 0.0f, 1.0f };
    dev->SetViewport(&vp);
    dev->SetVertexShader(nullptr);
    dev->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
    dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN |
                                                    D3DCOLORWRITEENABLE_BLUE);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, blend ? TRUE : FALSE);
    dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    dev->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
}

// Runs shader over the whole render target. s0 = the image, s1 = that effect's last output (when history is given;
// created here, the caller releases it on device reset), s2 = depth (world passes).
// c0 = time, aspect, strength; c1 = texel; c2 onward = extra (extraCount float4 values).
inline void FullScreenPass(IDirect3DDevice9* dev, Frame& f, IDirect3DPixelShader9* shader, float seconds,
                           float strength, IDirect3DBaseTexture9* depth = nullptr, const float* extra = nullptr,
                           UINT extraCount = 0, IDirect3DTexture9** history = nullptr)
{
    IDirect3DSurface9* target = nullptr;
    if (FAILED(dev->GetRenderTarget(0, &target))) return;
    if (f.Ensure(dev, target, true) && Copy(dev, target, f.scene)) {
        if (history) {
            D3DSURFACE_DESC have = {}, want = {};
            target->GetDesc(&want);
            if (*history && (FAILED((*history)->GetLevelDesc(0, &have)) || have.Width != want.Width ||
                             have.Height != want.Height))
                SafeRelease(*history);
            if (!*history)
                dev->CreateTexture(want.Width, want.Height, 1, D3DUSAGE_RENDERTARGET, want.Format, D3DPOOL_DEFAULT,
                                   history, nullptr);
        }
        f.state->Capture();
        Set2DStates(dev, f.width, f.height, false);
        for (DWORD s = 0; s < 2; ++s) {
            dev->SetSamplerState(s, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
            dev->SetSamplerState(s, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
            dev->SetSamplerState(s, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
            dev->SetSamplerState(s, D3DSAMP_ADDRESSU, D3DTADDRESS_MIRROR);
            dev->SetSamplerState(s, D3DSAMP_ADDRESSV, D3DTADDRESS_MIRROR);
            dev->SetSamplerState(s, D3DSAMP_SRGBTEXTURE, FALSE);
        }
        dev->SetTexture(0, f.scene);
        dev->SetTexture(1, history ? *history : nullptr);
        if (depth) { // exact texels, no filtering across edges
            dev->SetSamplerState(2, D3DSAMP_MINFILTER, D3DTEXF_POINT);
            dev->SetSamplerState(2, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
            dev->SetSamplerState(2, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
            dev->SetSamplerState(2, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
            dev->SetSamplerState(2, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
            dev->SetSamplerState(2, D3DSAMP_SRGBTEXTURE, FALSE);
            dev->SetTexture(2, depth);
        }
        const float c[8] = { seconds, static_cast<float>(f.width) / f.height, strength, 0.0f,
                             1.0f / f.width, 1.0f / f.height, static_cast<float>(f.width),
                             static_cast<float>(f.height) };
        dev->SetPixelShader(shader);
        dev->SetPixelShaderConstantF(0, c, 2);
        if (extraCount) dev->SetPixelShaderConstantF(2, extra, extraCount);
        const float w = static_cast<float>(f.width) - 0.5f, h = static_cast<float>(f.height) - 0.5f;
        const float quad[4][6] = { { -0.5f, -0.5f, 0, 1, 0, 0 }, { w, -0.5f, 0, 1, 1, 0 },
                                   { -0.5f, h, 0, 1, 0, 1 },     { w, h, 0, 1, 1, 1 } };
        dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
        dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(quad[0]));
        dev->SetTexture(0, nullptr);
        dev->SetTexture(1, nullptr);
        dev->SetTexture(2, nullptr);
        f.state->Apply();
        if (history && *history) Copy(dev, target, *history);
    }
    target->Release();
}

inline bool KeyPressed(const MW3NCP_PluginAPI* api, int vk, bool& wasDown)
{
    const bool focused = GetForegroundWindow() == static_cast<HWND>(api->GetGameWindow());
    const bool down = focused && (GetAsyncKeyState(vk) & 0x8000) != 0;
    const bool pressed = down && !wasDown;
    wasDown = down;
    return pressed;
}

inline float Seconds()
{
    static ULONGLONG start = GetTickCount64();
    return static_cast<float>(GetTickCount64() - start) * 0.001f;
}

} // namespace fx
