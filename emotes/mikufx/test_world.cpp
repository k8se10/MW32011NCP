// Runs World::Record the way the game's frame does, against a made-up street: a floor, a wall and someone standing at the
// emote's place, with D3D12's checking layer on. Writes what comes out. Usage: test_world <out folder>
#define _CRT_SECURE_NO_WARNINGS
#define NOMINMAX
#include <windows.h>
#include <chrono>
#include <cstdio>
#include "world.hpp"
#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3dcompiler.lib")
#pragma comment(lib, "dxguid.lib")
using namespace mikufx;
template <class T> using Ptr = Microsoft::WRL::ComPtr<T>;
#define OK(x) do { const HRESULT hr_ = (x); if (FAILED(hr_)) { printf("line %d: 0x%08lX\n", __LINE__, hr_); return 1; } } while (0)
constexpr int W = 1920, H = 1080;
constexpr float kNear = 0.1f / 0.0254f, kFar = 8000 / 0.0254f;
int main(int, char** v)
{
    const std::string out = v[1];
    Ptr<ID3D12Debug1> debug;
    OK(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));
    debug->EnableDebugLayer();
    debug->SetEnableGPUBasedValidation(TRUE);
    Ptr<ID3D12Device> dev;
    OK(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&dev)));
    Ptr<ID3D12InfoQueue> info;
    OK(dev.As(&info));
    Ptr<ID3D12CommandQueue> queue; const D3D12_COMMAND_QUEUE_DESC qd{}; OK(dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue)));
    Ptr<ID3D12CommandAllocator> alloc; OK(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc)));
    Ptr<ID3D12GraphicsCommandList> list; OK(dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc.Get(), nullptr, IID_PPV_ARGS(&list))); OK(list->Close());
    Ptr<ID3D12Fence> fence; OK(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence))); UINT64 done = 0;
    const auto run = [&] { list->Close(); ID3D12CommandList* l[] = { list.Get() }; queue->ExecuteCommandLists(1, l); queue->Signal(fence.Get(), ++done); while (fence->GetCompletedValue() < done) Sleep(0); };
    const auto texture = [&](DXGI_FORMAT f, D3D12_RESOURCE_FLAGS flags) { D3D12_HEAP_PROPERTIES h{ D3D12_HEAP_TYPE_DEFAULT }; D3D12_RESOURCE_DESC d{}; d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; d.Width = W; d.Height = H; d.DepthOrArraySize = 1; d.MipLevels = 1; d.SampleDesc.Count = 1; d.Format = f; d.Flags = flags; Ptr<ID3D12Resource> r; dev->CreateCommittedResource(&h, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&r)); return r; };
    const auto buffer = [&](UINT64 n, D3D12_HEAP_TYPE t, D3D12_RESOURCE_STATES s) { D3D12_HEAP_PROPERTIES h{ t }; D3D12_RESOURCE_DESC d{}; d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; d.Width = n; d.Height = 1; d.DepthOrArraySize = 1; d.MipLevels = 1; d.SampleDesc.Count = 1; d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR; Ptr<ID3D12Resource> r; dev->CreateCommittedResource(&h, D3D12_HEAP_FLAG_NONE, &d, s, nullptr, IID_PPV_ARGS(&r)); return r; };
    const auto depth = texture(DXGI_FORMAT_R32_TYPELESS, D3D12_RESOURCE_FLAG_NONE), picture = texture(DXGI_FORMAT_R16G16B16A16_FLOAT, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    const UINT rowD = W * 4, rowP = W * 8; // both multiples of 256
    const auto upD = buffer(UINT64(rowD) * H, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ), upP = buffer(UINT64(rowP) * H, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ), back = buffer(UINT64(rowP) * H, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
    const auto half = [](float f) { unsigned u; memcpy(&u, &f, 4); const int e = int(u >> 23 & 255) - 112; return static_cast<unsigned short>(e <= 0 ? 0 : e << 10 | (u >> 13 & 1023)); };
    const auto barrier = [&](ID3D12Resource* r, D3D12_RESOURCE_STATES a, D3D12_RESOURCE_STATES b) { D3D12_RESOURCE_BARRIER x{}; x.Transition = { r, 0, a, b }; list->ResourceBarrier(1, &x); };
    World world;
    struct Shot { const char* name; float t, yaw, pitch, bright; V cam; } shots[] = { { "behind", 7.0f, 0.15f, -0.10f, 1, { 20, -130, 82 } }, { "front", 8.8f, 2.9f, 0.0f, 0.02f, { -40, 170, 60 } }, { "side", 6.4f, 1.35f, -0.05f, 1, { 190, 60, 62 } } };
    for (const Shot& q : shots) {
        Scene scene;
        State s; s.fy = 1.15f; s.fx = s.fy * H / W;
        s.ahead = { -std::sin(q.yaw) * std::cos(q.pitch), std::cos(q.yaw) * std::cos(q.pitch), std::sin(q.pitch) }; s.right = { std::cos(q.yaw), std::sin(q.yaw), 0 }; s.up = cross(s.right, s.ahead);
        s.feet = q.cam * -1.0f; s.chest = s.feet + V{ 0, 0, 50 };
        // The street, by following every pixel's line of sight: floor, a wall at y = 600, a pillar at x = 60, and the dancer.
        float* d = nullptr; unsigned short* p = nullptr;
        OK(upD->Map(0, nullptr, reinterpret_cast<void**>(&d))); OK(upP->Map(0, nullptr, reinterpret_cast<void**>(&p)));
        for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
            const V ray = s.ahead + s.right * (((x + 0.5f) / W - 0.5f) / s.fx) + s.up * ((0.5f - (y + 0.5f) / H) / s.fy);
            float z = 1e6f; V c{ 0.05f, 0.08f, 0.16f };
            const auto hit = [&](float t, V colour) { if (t > 5 && t < z) { z = t; c = colour; } };
            if (ray.z < 0) { const float t = -q.cam.z / ray.z; const V at = q.cam + ray * t; const bool dark = (static_cast<int>(std::floor(at.x / 40)) + static_cast<int>(std::floor(at.y / 40))) & 1; hit(t, V{ 1, 1, 1 } * (dark ? 0.10f : 0.16f)); }
            if (ray.y > 0) hit((600 - q.cam.y) / ray.y, { 0.20f, 0.14f, 0.10f });
            const auto post = [&](float cx, float cy, float r, float z0, float z1, V colour) { const float ox = q.cam.x - cx, oy = q.cam.y - cy, a = ray.x * ray.x + ray.y * ray.y, b = ox * ray.x + oy * ray.y, k = b * b - a * (ox * ox + oy * oy - r * r); if (k < 0) return; const float t = (-b - std::sqrt(k)) / a, h = q.cam.z + ray.z * t; if (h > z0 && h < z1) hit(t, colour * (0.5f + 0.5f * std::sqrt(k) / (r * std::sqrt(a)))); };
            post(60, 60, 7, 0, 90, { 0.35f, 0.08f, 0.05f });
            post(-5, 0, 4, 0, 34, { 0.06f, 0.07f, 0.12f }); post(5, 0, 4, 0, 34, { 0.06f, 0.07f, 0.12f }); post(0, 0, 9, 34, 60, { 0.25f, 0.22f, 0.20f }); post(0, 0, 4.5f, 60, 72, { 0.30f, 0.17f, 0.11f });
            d[y * W + x] = z > 9e5f ? 0 : (kNear * kFar / z - kNear) / (kFar - kNear);
            unsigned short* o = p + (static_cast<size_t>(y) * W + x) * 4; o[0] = half(c.x * q.bright); o[1] = half(c.y * q.bright); o[2] = half(c.z * q.bright); o[3] = half(1);
        }
        upD->Unmap(0, nullptr); upP->Unmap(0, nullptr);
        int drawn = 0, n = 0; double cpu = 0;
        for (float t = q.t - 0.5f; t <= q.t + 0.001f; t += 1 / 60.0f, ++n) {
            s.t = t; s.beam = true; s.charge = 0; s.power = 1; s.time = t - 5.4f; s.way = norm({ 0.12f * std::sin(t), 1, 0 }); s.from = s.feet + V{ 0, 14, 52 }; s.length = 590; s.wall = true;
            OK(alloc->Reset()); OK(list->Reset(alloc.Get(), nullptr));
            const auto copy = [&](ID3D12Resource* to, ID3D12Resource* from, DXGI_FORMAT f, UINT row) { D3D12_TEXTURE_COPY_LOCATION a{ to, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX }, b{ from, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT }; b.PlacedFootprint.Footprint = { f, W, H, 1, row }; list->CopyTextureRegion(&a, 0, 0, 0, &b, nullptr); };
            copy(depth.Get(), upD.Get(), DXGI_FORMAT_R32_FLOAT, rowD); copy(picture.Get(), upP.Get(), DXGI_FORMAT_R16G16B16A16_FLOAT, rowP);
            barrier(depth.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE); barrier(picture.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            const auto a = std::chrono::steady_clock::now();
            drawn += world.Record(list.Get(), depth.Get(), W, H, picture.Get(), s, scene.Build(s, 1 / 60.0f), kNear, kFar, n == 0);
            cpu += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
            barrier(picture.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
            D3D12_TEXTURE_COPY_LOCATION to{ back.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT }, from{ picture.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX }; to.PlacedFootprint.Footprint = { DXGI_FORMAT_R16G16B16A16_FLOAT, W, H, 1, rowP }; list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
            barrier(depth.Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST); barrier(picture.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
            run();
            if (!drawn) { Sleep(200); t -= 1 / 60.0f; if (n > 100) break; }
        }
        printf("%-7s drawn %d of %d, %.2f ms to record, brightness 2^%.2f %s\n", q.name, drawn, n, cpu / n, world.level.load(), world.error.c_str());
        void* m; OK(back->Map(0, nullptr, &m)); FILE* o = fopen((out + "/w_" + q.name + ".bin").c_str(), "wb"); fwrite(m, 1, size_t(rowP) * H, o); fclose(o); back->Unmap(0, nullptr);
    }
    OK(dev->GetDeviceRemovedReason());
    const UINT64 n = info->GetNumStoredMessages();
    printf("%llu messages from the checking layer\n", n);
    for (UINT64 i = 0; i < n && i < 12; ++i) { SIZE_T len = 0; info->GetMessage(i, nullptr, &len); std::vector<char> b(len); auto* m = reinterpret_cast<D3D12_MESSAGE*>(b.data()); info->GetMessage(i, m, &len); printf("  [%d] %.300s\n", m->Severity, m->pDescription); }
}
