// 2D drawing for the emote wheel: PNG textures (WIC), text (GDI, cached) and flat quads.
#pragma once
#include <d3d9.h>
#include <wincodec.h>
#include <map>
#include "media.hpp"

namespace draw {

struct Image { IDirect3DTexture9* tex = nullptr; int w = 0, h = 0; bool tried = false; };
inline std::map<std::wstring, Image> g_images;
inline std::map<std::string, Image> g_text;
inline int g_loadsLeft = 0; // files read from disk this frame, so opening a page does not hitch

inline void ReleaseAll()
{
    for (auto& i : g_images) if (i.second.tex) i.second.tex->Release();
    for (auto& i : g_text) if (i.second.tex) i.second.tex->Release();
    g_images.clear();
    g_text.clear();
}

inline bool Upload(IDirect3DDevice9* dev, const BYTE* bgra, int w, int h, Image& out)
{
    IDirect3DTexture9* staging = nullptr;
    if (FAILED(dev->CreateTexture(w, h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &staging, nullptr))) return false;
    D3DLOCKED_RECT lr;
    bool ok = SUCCEEDED(staging->LockRect(0, &lr, nullptr, 0));
    if (ok) {
        for (int y = 0; y < h; ++y) memcpy(static_cast<BYTE*>(lr.pBits) + y * lr.Pitch, bgra + y * w * 4, w * 4);
        staging->UnlockRect(0);
        ok = SUCCEEDED(dev->CreateTexture(w, h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &out.tex, nullptr)) &&
             SUCCEEDED(dev->UpdateTexture(staging, out.tex));
    }
    staging->Release();
    out.w = w;
    out.h = h;
    return ok;
}

inline const Image* Png(IDirect3DDevice9* dev, const std::wstring& path)
{
    Image& img = g_images[path];
    if (img.tried) return img.tex ? &img : nullptr;
    if (g_loadsLeft <= 0) return nullptr;
    --g_loadsLeft;
    img.tried = true;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    static IWICImagingFactory* wic = nullptr;
    if (!wic && FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) return nullptr;
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* conv = nullptr;
    UINT w = 0, h = 0;
    if (SUCCEEDED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)) &&
        SUCCEEDED(dec->GetFrame(0, &frame)) && SUCCEEDED(wic->CreateFormatConverter(&conv)) &&
        SUCCEEDED(conv->Initialize(frame, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) &&
        SUCCEEDED(conv->GetSize(&w, &h)) && w && h && w <= 4096 && h <= 4096) {
        std::vector<BYTE> px(static_cast<size_t>(w) * h * 4);
        if (SUCCEEDED(conv->CopyPixels(nullptr, w * 4, static_cast<UINT>(px.size()), px.data()))) Upload(dev, px.data(), w, h, img);
    }
    if (conv) conv->Release();
    if (frame) frame->Release();
    if (dec) dec->Release();
    return img.tex ? &img : nullptr;
}

inline const Image* TextImage(IDirect3DDevice9* dev, const std::string& s, int px)
{
    if (s.empty() || px < 6) return nullptr;
    Image& img = g_text[std::to_string(px) + "|" + s];
    if (img.tried) return img.tex ? &img : nullptr;
    img.tried = true;
    wchar_t wide[256] = L"";
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, wide, 255);
    HDC dc = CreateCompatibleDC(nullptr);
    HFONT font = CreateFontW(-px, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI");
    HGDIOBJ oldFont = SelectObject(dc, font);
    SIZE sz = {};
    GetTextExtentPoint32W(dc, wide, static_cast<int>(wcslen(wide)), &sz);
    const int w = sz.cx + 4, h = sz.cy + 4;
    BITMAPINFO bi = {};
    bi.bmiHeader = { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB };
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bmp) {
        HGDIOBJ oldBmp = SelectObject(dc, bmp);
        SetTextColor(dc, RGB(255, 255, 255));
        SetBkColor(dc, 0);
        TextOutW(dc, 2, 2, wide, static_cast<int>(wcslen(wide)));
        GdiFlush();
        BYTE* p = static_cast<BYTE*>(bits);
        for (int i = 0; i < w * h; ++i, p += 4) { p[3] = p[1]; p[0] = p[1] = p[2] = 255; }
        Upload(dev, static_cast<BYTE*>(bits), w, h, img);
        SelectObject(dc, oldBmp);
        DeleteObject(bmp);
    }
    SelectObject(dc, oldFont);
    DeleteObject(font);
    DeleteDC(dc);
    return img.tex ? &img : nullptr;
}

inline void Quad(IDirect3DDevice9* dev, IDirect3DTexture9* tex, float x, float y, float w, float h, DWORD color)
{
    struct V { float x, y, z, rhw; DWORD c; float u, v; };
    const V q[4] = { { x - .5f, y - .5f, 0, 1, color, 0, 0 }, { x + w - .5f, y - .5f, 0, 1, color, 1, 0 },
                     { x - .5f, y + h - .5f, 0, 1, color, 0, 1 }, { x + w - .5f, y + h - .5f, 0, 1, color, 1, 1 } };
    dev->SetTexture(0, tex);
    dev->SetTextureStageState(0, D3DTSS_COLOROP, tex ? D3DTOP_MODULATE : D3DTOP_SELECTARG2);
    dev->SetTextureStageState(0, D3DTSS_ALPHAOP, tex ? D3DTOP_MODULATE : D3DTOP_SELECTARG2);
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(V));
}
inline void Centred(IDirect3DDevice9* dev, const Image* i, float cx, float cy, float w, float h, float alpha)
{
    if (i) Quad(dev, i->tex, cx - w / 2, cy - h / 2, w, h, D3DCOLOR_ARGB(static_cast<int>(alpha * 255), 255, 255, 255));
}
inline void Text(IDirect3DDevice9* dev, const std::string& s, float cx, float cy, int px, DWORD color)
{
    if (const Image* i = TextImage(dev, s, px)) {
        const float x = floorf(cx - i->w / 2.0f), y = floorf(cy - i->h / 2.0f);
        Quad(dev, i->tex, x + 1, y + 1, static_cast<float>(i->w), static_cast<float>(i->h), (color & 0xFF000000) | 0x000000);
        Quad(dev, i->tex, x, y, static_cast<float>(i->w), static_cast<float>(i->h), color);
    }
}
inline void Begin(IDirect3DDevice9* dev)
{
    dev->SetPixelShader(nullptr);
    dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
    dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    dev->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    dev->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    dev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    dev->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
}

} // namespace draw
