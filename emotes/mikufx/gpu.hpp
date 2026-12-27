// Draws a Scene into a picture on the graphics card, with a small Direct3D 11 device of its own: nothing of the game's is
// touched. The light is added up in 16-bit floats and turned into plain RGBA at the end.
#pragma once
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstring>
#include <string>
#include "scene.hpp"
#include "shader.hpp"

namespace mikufx {

class Gpu {
public:
    std::string error;
    int width = 0, height = 0;

    bool Open()
    {
        const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
        if (Failed("device", D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, &level, 1, D3D11_SDK_VERSION, &device_, nullptr, &context_))) return false;
        Ptr<ID3DBlob> corner, draw, whole, finish;
        if (!Compile("Corner", "vs_5_0", corner) || !Compile("Draw", "ps_5_0", draw) || !Compile("Whole", "vs_5_0", whole) || !Compile("Finish", "ps_5_0", finish)) return false;
        if (Failed("shaders", device_->CreateVertexShader(corner->GetBufferPointer(), corner->GetBufferSize(), nullptr, &corner_)) ||
            Failed("shaders", device_->CreatePixelShader(draw->GetBufferPointer(), draw->GetBufferSize(), nullptr, &draw_)) ||
            Failed("shaders", device_->CreateVertexShader(whole->GetBufferPointer(), whole->GetBufferSize(), nullptr, &whole_)) ||
            Failed("shaders", device_->CreatePixelShader(finish->GetBufferPointer(), finish->GetBufferSize(), nullptr, &finish_))) return false;
        D3D11_BUFFER_DESC b{ sizeof(Frame), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0 };
        if (Failed("buffers", device_->CreateBuffer(&b, nullptr, &frame_))) return false;
        b = { sizeof(Shape) * kMost, D3D11_USAGE_DYNAMIC, D3D11_BIND_SHADER_RESOURCE, D3D11_CPU_ACCESS_WRITE, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, sizeof(Shape) };
        if (Failed("buffers", device_->CreateBuffer(&b, nullptr, &shapes_)) || Failed("buffers", device_->CreateShaderResourceView(shapes_.Get(), nullptr, &shapesView_))) return false;
        D3D11_BLEND_DESC blend{};
        blend.RenderTarget[0] = { TRUE, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL };
        D3D11_RASTERIZER_DESC raster{};
        raster.FillMode = D3D11_FILL_SOLID;
        raster.CullMode = D3D11_CULL_NONE;
        raster.DepthClipEnable = TRUE;
        return !Failed("states", device_->CreateBlendState(&blend, &blend_)) && !Failed("states", device_->CreateRasterizerState(&raster, &raster_));
    }

    // Draws, waits for the card and hands over the rows: `read(pixels, bytes per row)`.
    template <class F> bool Draw(const State& s, const std::vector<Shape>& shapes, int w, int h, F read)
    {
        if ((w != width || h != height) && !Resize(w, h)) return false;
        const V end = (s.from + s.way * s.length) * -1.0f;
        const Frame f{ { s.right.x, s.right.y, s.right.z, s.fx }, { s.up.x, s.up.y, s.up.z, s.fy }, { s.ahead.x, s.ahead.y, s.ahead.z, 0 },
            { s.from.x, s.from.y, s.from.z, 0 }, { s.way.x, s.way.y, s.way.z, 0 }, { end.x, end.y, end.z, s.wall ? 1.0f : 0.0f },
            { s.power, s.charge, s.time, s.length }, { static_cast<float>(w), static_cast<float>(h), 0, 0 } };
        const UINT count = static_cast<UINT>(std::min<size_t>(shapes.size(), kMost));
        if (!Put(frame_.Get(), &f, sizeof(f)) || !Put(shapes_.Get(), shapes.data(), count * sizeof(Shape))) return false;
        const float none[4] = {};
        ID3D11ShaderResourceView* const empty = nullptr;
        const D3D11_VIEWPORT port{ 0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1 };
        context_->ClearRenderTargetView(lightTarget_.Get(), none);
        context_->OMSetRenderTargets(1, lightTarget_.GetAddressOf(), nullptr);
        context_->OMSetBlendState(blend_.Get(), nullptr, 0xFFFFFFFF);
        context_->RSSetState(raster_.Get());
        context_->RSSetViewports(1, &port);
        context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        context_->VSSetShader(corner_.Get(), nullptr, 0);
        context_->PSSetShader(draw_.Get(), nullptr, 0);
        context_->VSSetConstantBuffers(0, 1, frame_.GetAddressOf());
        context_->PSSetConstantBuffers(0, 1, frame_.GetAddressOf());
        context_->VSSetShaderResources(0, 1, shapesView_.GetAddressOf());
        context_->PSSetShaderResources(0, 1, shapesView_.GetAddressOf());
        if (count) context_->DrawInstanced(4, count, 0, 0);
        context_->OMSetRenderTargets(1, pictureTarget_.GetAddressOf(), nullptr);
        context_->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
        context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context_->VSSetShader(whole_.Get(), nullptr, 0);
        context_->PSSetShader(finish_.Get(), nullptr, 0);
        context_->PSSetShaderResources(0, 1, lightView_.GetAddressOf());
        context_->Draw(3, 0);
        context_->PSSetShaderResources(0, 1, &empty);
        context_->CopyResource(copy_.Get(), picture_.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        if (Failed("reading back", context_->Map(copy_.Get(), 0, D3D11_MAP_READ, 0, &m))) return false;
        read(static_cast<const unsigned char*>(m.pData), m.RowPitch);
        context_->Unmap(copy_.Get(), 0);
        return true;
    }

private:
    template <class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    static constexpr size_t kMost = 1024;
    struct Four { float x, y, z, w; };
    struct Frame { Four right, up, ahead, from, way, eyeEnd, power, size; }; // as in the shader
    Ptr<ID3D11Device> device_;
    Ptr<ID3D11DeviceContext> context_;
    Ptr<ID3D11VertexShader> corner_, whole_;
    Ptr<ID3D11PixelShader> draw_, finish_;
    Ptr<ID3D11Buffer> frame_, shapes_;
    Ptr<ID3D11ShaderResourceView> shapesView_, lightView_;
    Ptr<ID3D11BlendState> blend_;
    Ptr<ID3D11RasterizerState> raster_;
    Ptr<ID3D11Texture2D> light_, picture_, copy_;
    Ptr<ID3D11RenderTargetView> lightTarget_, pictureTarget_;

    bool Failed(const char* what, HRESULT hr)
    {
        if (SUCCEEDED(hr)) return false;
        char text[96];
        snprintf(text, sizeof(text), "%s failed (0x%08lX)", what, static_cast<unsigned long>(hr));
        error = text;
        return true;
    }
    bool Compile(const char* entry, const char* model, Ptr<ID3DBlob>& code)
    {
        Ptr<ID3DBlob> why;
        if (SUCCEEDED(D3DCompile(kShader, sizeof(kShader) - 1, "mikufx", nullptr, nullptr, entry, model, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &why))) return true;
        error = std::string(entry) + ": " + (why ? static_cast<const char*>(why->GetBufferPointer()) : "does not compile");
        return false;
    }
    bool Put(ID3D11Buffer* to, const void* from, size_t bytes)
    {
        D3D11_MAPPED_SUBRESOURCE m{};
        if (Failed("writing a buffer", context_->Map(to, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return false;
        if (bytes) std::memcpy(m.pData, from, bytes);
        context_->Unmap(to, 0);
        return true;
    }
    bool Resize(int w, int h)
    {
        light_.Reset(); picture_.Reset(); copy_.Reset(); lightView_.Reset(); lightTarget_.Reset(); pictureTarget_.Reset();
        width = height = 0;
        D3D11_TEXTURE2D_DESC d{};
        d.Width = w; d.Height = h; d.MipLevels = d.ArraySize = 1; d.SampleDesc.Count = 1;
        d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (Failed("pictures", device_->CreateTexture2D(&d, nullptr, &light_)) || Failed("pictures", device_->CreateShaderResourceView(light_.Get(), nullptr, &lightView_)) ||
            Failed("pictures", device_->CreateRenderTargetView(light_.Get(), nullptr, &lightTarget_))) return false;
        d.Format = DXGI_FORMAT_R8G8B8A8_UNORM; d.BindFlags = D3D11_BIND_RENDER_TARGET;
        if (Failed("pictures", device_->CreateTexture2D(&d, nullptr, &picture_)) || Failed("pictures", device_->CreateRenderTargetView(picture_.Get(), nullptr, &pictureTarget_))) return false;
        d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (Failed("pictures", device_->CreateTexture2D(&d, nullptr, &copy_))) return false;
        width = w; height = h;
        return true;
    }
};

} // namespace mikufx
