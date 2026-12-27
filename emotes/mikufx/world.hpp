// Adds the effects to the game's own picture, so people, cars and walls hide them and the game's exposure and glow act on
// them. VODKA has NVIDIA's DLSS finish every frame: that call is given the game's distances (depth) and returns its picture
// before exposure and HUD. Right after it, on the same command list, World::Record draws. The runner restores everything it
// uses after DLSS, so nothing else has to be put back.
#pragma once
#include <d3d12.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <atomic>
#include <cstring>
#include <string>
#include <thread>
#include "scene.hpp"
#include "shader.hpp"

namespace mikufx {

class World {
public:
    std::string error;                       // valid once Broken()
    float brightness = 1;
    std::atomic<float> level{ 0 };           // log2 of the picture's usual brightness, a few frames late
    bool Broken() const { return broken_; }
    ~World() { if (maker_.joinable()) maker_.join(); }

    // Gets the shaders made, away from the game's thread. Called from the first frame on, so they are there for the first beam.
    bool Ready(ID3D12GraphicsCommandList* list)
    {
        if (ready_ || broken_) return ready_;
        if (!device_) {
            if (Failed("device", list->GetDevice(IID_PPV_ARGS(&device_)))) { broken_ = true; return false; }
            maker_ = std::thread([this] { if (Make()) ready_ = true; else broken_ = true; });
        }
        return false;
    }

    // Records the effects. `depth` is readable by compute shaders, `picture` writable, as DLSS gets them. False: nothing drawn.
    bool Record(ID3D12GraphicsCommandList* list, ID3D12Resource* depth, unsigned depthW, unsigned depthH, ID3D12Resource* picture,
        const State& s, const std::vector<Shape>& shapes, float nearInches, float farInches, bool again)
    {
        if (!Ready(list) || shapes.empty() || list->GetType() != D3D12_COMMAND_LIST_TYPE_DIRECT) return false;
        const D3D12_RESOURCE_DESC pd = picture->GetDesc(), dd = depth->GetDesc();
        const DXGI_FORMAT format = Lit(pd.Format), distances = Distance(dd.Format);
        if (pd.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || dd.SampleDesc.Count != 1 || !Writable(format) || distances == DXGI_FORMAT_UNKNOWN) {
            char text[96];
            snprintf(text, sizeof(text), "the game's picture (format %d) or depth (format %d) cannot be used", pd.Format, dd.Format);
            error = text;
            broken_ = true;
            return false;
        }
        const unsigned w = static_cast<unsigned>(pd.Width), h = pd.Height;
        if ((w != width_ || h != height_) && !Resize(w, h)) { broken_ = true; return false; }
        depthW = std::min(depthW, static_cast<unsigned>(dd.Width)); depthH = std::min(depthH, dd.Height);

        const unsigned slot = slot_++ % kSlots;
        if (slot_ > kSlots) level = reinterpret_cast<const float*>(levels_)[slot * 4 + 1]; // written that many frames ago
        unsigned char* const memory = upload_ + static_cast<size_t>(slot) * kSlotBytes;
        const D3D12_GPU_VIRTUAL_ADDRESS at = uploadBuffer_->GetGPUVirtualAddress() + static_cast<UINT64>(slot) * kSlotBytes;
        const V end = (s.from + s.way * s.length) * -1.0f;
        const float frame[8][4] = { { s.right.x, s.right.y, s.right.z, s.fx }, { s.up.x, s.up.y, s.up.z, s.fy }, { s.ahead.x, s.ahead.y, s.ahead.z, 0 },
            { s.from.x, s.from.y, s.from.z, 0 }, { s.way.x, s.way.y, s.way.z, 0 }, { end.x, end.y, end.z, s.wall ? 1.0f : 0.0f },
            { s.power, s.charge, s.time, s.length }, { static_cast<float>(w), static_cast<float>(h), 0, 0 } };
        const float extra[8] = { nearInches, farInches, static_cast<float>(depthW), static_cast<float>(depthH), brightness, again ? 1.0f : 0.0f, 0, 0 };
        const UINT count = static_cast<UINT>(std::min<size_t>(shapes.size(), kMost));
        std::memcpy(memory, frame, sizeof(frame));
        std::memcpy(memory + 256, extra, sizeof(extra));
        std::memcpy(memory + 512, shapes.data(), count * sizeof(Shape));

        // Every slot has its own descriptors: the card may still be reading the last frames'.
        const UINT step = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        D3D12_CPU_DESCRIPTOR_HANDLE cpu = views_->GetCPUDescriptorHandleForHeapStart();
        D3D12_GPU_DESCRIPTOR_HANDLE gpu = views_->GetGPUDescriptorHandleForHeapStart();
        cpu.ptr += static_cast<size_t>(slot) * 6 * step; gpu.ptr += static_cast<UINT64>(slot) * 6 * step;
        const auto next = [&cpu, step] { const D3D12_CPU_DESCRIPTOR_HANDLE c = cpu; cpu.ptr += step; return c; };
        const auto read = [&](ID3D12Resource* r, DXGI_FORMAT f) {
            D3D12_SHADER_RESOURCE_VIEW_DESC v{};
            v.Format = f; v.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; v.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; v.Texture2D.MipLevels = 1;
            device_->CreateShaderResourceView(r, &v, next());
        };
        const auto write = [&](ID3D12Resource* r, DXGI_FORMAT f) {
            D3D12_UNORDERED_ACCESS_VIEW_DESC v{};
            v.Format = f; v.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            device_->CreateUnorderedAccessView(r, nullptr, &v, next());
        };
        read(scene_.Get(), DXGI_FORMAT_R32_FLOAT); read(depth, distances); read(light_.Get(), DXGI_FORMAT_R16G16B16A16_FLOAT);
        write(scene_.Get(), DXGI_FORMAT_R32_FLOAT); write(picture, format);
        D3D12_UNORDERED_ACCESS_VIEW_DESC lv{};
        lv.ViewDimension = D3D12_UAV_DIMENSION_BUFFER; lv.Buffer.NumElements = 1; lv.Buffer.StructureByteStride = 16;
        device_->CreateUnorderedAccessView(level_.Get(), nullptr, &lv, next());

        ID3D12DescriptorHeap* const heaps[] = { views_.Get() };
        const auto change = [list](ID3D12Resource* r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) {
            D3D12_RESOURCE_BARRIER b{};
            b.Transition = { r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, from, to };
            list->ResourceBarrier(1, &b);
        };
        const auto finished = [list] { D3D12_RESOURCE_BARRIER b{}; b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV; list->ResourceBarrier(1, &b); };

        finished(); // DLSS's own writes
        change(scene_.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        list->SetDescriptorHeaps(1, heaps);
        list->SetComputeRootSignature(root_.Get());
        list->SetComputeRootConstantBufferView(0, at);
        list->SetComputeRootConstantBufferView(2, at + 256);
        list->SetComputeRootDescriptorTable(3, gpu);
        list->SetPipelineState(distances_.Get());
        list->Dispatch((w + 7) / 8, (h + 7) / 8, 1);
        list->SetPipelineState(measure_.Get());
        list->Dispatch(1, 1, 1);
        change(scene_.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);

        const D3D12_CPU_DESCRIPTOR_HANDLE target = targets_->GetCPUDescriptorHandleForHeapStart();
        const float none[4] = {};
        const D3D12_VIEWPORT port{ 0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1 };
        const D3D12_RECT whole{ 0, 0, static_cast<LONG>(w), static_cast<LONG>(h) };
        list->OMSetRenderTargets(1, &target, FALSE, nullptr);
        list->ClearRenderTargetView(target, none, 0, nullptr);
        list->RSSetViewports(1, &port);
        list->RSSetScissorRects(1, &whole);
        list->SetGraphicsRootSignature(root_.Get());
        list->SetGraphicsRootConstantBufferView(0, at);
        list->SetGraphicsRootShaderResourceView(1, at + 512);
        list->SetGraphicsRootDescriptorTable(3, gpu);
        list->SetPipelineState(draw_.Get());
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        list->DrawInstanced(4, count, 0, 0);

        change(light_.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        finished(); // Measure's result
        list->SetPipelineState(merge_.Get());
        list->Dispatch((w + 7) / 8, (h + 7) / 8, 1);
        finished();
        change(light_.Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
        change(level_.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
        list->CopyBufferRegion(readback_.Get(), static_cast<UINT64>(slot) * 16, level_.Get(), 0, 16);
        change(level_.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
        return true;
    }

private:
    template <class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    static constexpr size_t kMost = 1024, kSlotBytes = (512 + kMost * sizeof(Shape) + 255) / 256 * 256;
    static constexpr unsigned kSlots = 12; // more frames than any runner keeps in flight
    Ptr<ID3D12Device> device_;
    Ptr<ID3D12RootSignature> root_;
    Ptr<ID3D12PipelineState> draw_, distances_, measure_, merge_;
    Ptr<ID3D12DescriptorHeap> views_, targets_;
    Ptr<ID3D12Resource> uploadBuffer_, readback_, level_, light_, scene_;
    std::vector<Ptr<ID3D12Resource>> old_; // sizes used before: the card may still be reading them
    unsigned char* upload_ = nullptr;
    const void* levels_ = nullptr;
    unsigned width_ = 0, height_ = 0, slot_ = 0;
    std::thread maker_;
    std::atomic<bool> ready_{ false }, broken_{ false };

    bool Failed(const char* what, HRESULT hr)
    {
        if (SUCCEEDED(hr)) return false;
        char text[96];
        snprintf(text, sizeof(text), "%s failed (0x%08lX)", what, static_cast<unsigned long>(hr));
        error = text;
        return true;
    }
    static DXGI_FORMAT Lit(DXGI_FORMAT f) { return f == DXGI_FORMAT_R16G16B16A16_TYPELESS ? DXGI_FORMAT_R16G16B16A16_FLOAT : f; }
    static DXGI_FORMAT Distance(DXGI_FORMAT f)
    {
        switch (f) {
        case DXGI_FORMAT_R32_TYPELESS: case DXGI_FORMAT_R32_FLOAT: return DXGI_FORMAT_R32_FLOAT;
        case DXGI_FORMAT_R32G8X24_TYPELESS: return DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
        case DXGI_FORMAT_R24G8_TYPELESS: return DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
        case DXGI_FORMAT_R16_TYPELESS: case DXGI_FORMAT_R16_UNORM: return DXGI_FORMAT_R16_UNORM;
        default: return DXGI_FORMAT_UNKNOWN;
        }
    }
    bool Writable(DXGI_FORMAT f)
    {
        if (f != DXGI_FORMAT_R16G16B16A16_FLOAT && f != DXGI_FORMAT_R11G11B10_FLOAT && f != DXGI_FORMAT_R32G32B32A32_FLOAT) return false;
        D3D12_FEATURE_DATA_FORMAT_SUPPORT s{ f };
        return SUCCEEDED(device_->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &s, sizeof(s))) && (s.Support2 & D3D12_FORMAT_SUPPORT2_UAV_TYPED_LOAD) && (s.Support2 & D3D12_FORMAT_SUPPORT2_UAV_TYPED_STORE);
    }
    bool Buffer(UINT64 bytes, D3D12_HEAP_TYPE heap, D3D12_RESOURCE_STATES state, D3D12_RESOURCE_FLAGS flags, Ptr<ID3D12Resource>& out)
    {
        D3D12_HEAP_PROPERTIES h{ heap };
        D3D12_RESOURCE_DESC d{};
        d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; d.Width = bytes; d.Height = 1; d.DepthOrArraySize = 1; d.MipLevels = 1; d.SampleDesc.Count = 1;
        d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR; d.Flags = flags;
        return !Failed("buffers", device_->CreateCommittedResource(&h, D3D12_HEAP_FLAG_NONE, &d, state, nullptr, IID_PPV_ARGS(&out)));
    }
    bool Compile(const char* entry, const char* model, Ptr<ID3DBlob>& code)
    {
        const D3D_SHADER_MACRO defines[] = { { "WORLD", "1" }, {} };
        Ptr<ID3DBlob> why;
        if (SUCCEEDED(D3DCompile(kShader, sizeof(kShader) - 1, "mikufx", defines, nullptr, entry, model, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &why))) return true;
        error = std::string(entry) + ": " + (why ? static_cast<const char*>(why->GetBufferPointer()) : "does not compile");
        return false;
    }
    bool Make()
    {
        D3D12_DESCRIPTOR_RANGE ranges[2]{};
        ranges[0] = { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 3, 1, 0, 0 };
        ranges[1] = { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 3, 0, 0, 3 };
        D3D12_ROOT_PARAMETER p[4]{};
        p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        p[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        p[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV; p[2].Descriptor.ShaderRegister = 1;
        p[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; p[3].DescriptorTable = { 2, ranges };
        const D3D12_ROOT_SIGNATURE_DESC rd{ 4, p, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE };
        Ptr<ID3DBlob> blob, why, corner, draw, code[3];
        if (Failed("root signature", D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &why)) ||
            Failed("root signature", device_->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&root_)))) return false;
        if (!Compile("Corner", "vs_5_0", corner) || !Compile("Draw", "ps_5_0", draw) || !Compile("Distances", "cs_5_0", code[0]) || !Compile("Measure", "cs_5_0", code[1]) || !Compile("Merge", "cs_5_0", code[2])) return false;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC g{};
        g.pRootSignature = root_.Get();
        g.VS = { corner->GetBufferPointer(), corner->GetBufferSize() };
        g.PS = { draw->GetBufferPointer(), draw->GetBufferSize() };
        g.BlendState.RenderTarget[0] = { TRUE, FALSE, D3D12_BLEND_ONE, D3D12_BLEND_INV_SRC_ALPHA, D3D12_BLEND_OP_ADD, D3D12_BLEND_ONE, D3D12_BLEND_INV_SRC_ALPHA, D3D12_BLEND_OP_ADD, D3D12_LOGIC_OP_NOOP, D3D12_COLOR_WRITE_ENABLE_ALL };
        g.SampleMask = UINT_MAX;
        g.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        g.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        g.RasterizerState.DepthClipEnable = TRUE;
        g.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        g.NumRenderTargets = 1;
        g.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
        g.SampleDesc.Count = 1;
        if (Failed("drawing pipeline", device_->CreateGraphicsPipelineState(&g, IID_PPV_ARGS(&draw_)))) return false;
        Ptr<ID3D12PipelineState>* const made[3] = { &distances_, &measure_, &merge_ };
        for (int i = 0; i < 3; ++i) {
            D3D12_COMPUTE_PIPELINE_STATE_DESC c{};
            c.pRootSignature = root_.Get();
            c.CS = { code[i]->GetBufferPointer(), code[i]->GetBufferSize() };
            if (Failed("compute pipeline", device_->CreateComputePipelineState(&c, IID_PPV_ARGS(made[i]->GetAddressOf())))) return false;
        }
        D3D12_DESCRIPTOR_HEAP_DESC h{ D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, kSlots * 6, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 };
        if (Failed("descriptors", device_->CreateDescriptorHeap(&h, IID_PPV_ARGS(&views_)))) return false;
        h = { D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
        if (Failed("descriptors", device_->CreateDescriptorHeap(&h, IID_PPV_ARGS(&targets_)))) return false;
        if (!Buffer(kSlotBytes * kSlots, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_RESOURCE_FLAG_NONE, uploadBuffer_) ||
            !Buffer(16 * kSlots, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_FLAG_NONE, readback_) ||
            !Buffer(16, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, level_)) return false;
        void *a = nullptr, *b = nullptr;
        const D3D12_RANGE nothing{};
        if (Failed("buffers", uploadBuffer_->Map(0, &nothing, &a)) || Failed("buffers", readback_->Map(0, nullptr, &b))) return false;
        upload_ = static_cast<unsigned char*>(a);
        levels_ = b;
        return true;
    }
    bool Resize(unsigned w, unsigned h)
    {
        if (light_) { old_.push_back(light_); old_.push_back(scene_); }
        light_.Reset(); scene_.Reset();
        width_ = height_ = 0;
        D3D12_HEAP_PROPERTIES heap{ D3D12_HEAP_TYPE_DEFAULT };
        D3D12_RESOURCE_DESC d{};
        d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; d.Width = w; d.Height = h; d.DepthOrArraySize = 1; d.MipLevels = 1; d.SampleDesc.Count = 1;
        d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; d.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        const D3D12_CLEAR_VALUE none{ d.Format, {} };
        if (Failed("pictures", device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_RENDER_TARGET, &none, IID_PPV_ARGS(&light_)))) return false;
        device_->CreateRenderTargetView(light_.Get(), nullptr, targets_->GetCPUDescriptorHandleForHeapStart());
        d.Format = DXGI_FORMAT_R32_FLOAT; d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        if (Failed("pictures", device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, nullptr, IID_PPV_ARGS(&scene_)))) return false;
        width_ = w; height_ = h;
        return true;
    }
};

} // namespace mikufx
