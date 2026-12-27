// The whole way: loads a stand-in for NVIDIA's _nvngx.dll (built from this file with FAKE_NGX) and vi-miku-fx.asi, sends a
// performance as the script does, calls "DLSS" as VODKA does and looks whether the picture got the beam.
// Usage: test_dlss <folder with both>
#define _CRT_SECURE_NO_WARNINGS
#define NOMINMAX
#include <windows.h>
#ifdef FAKE_NGX
extern "C" __declspec(dllexport) __declspec(noinline) unsigned NVSDK_NGX_D3D12_EvaluateFeature(void* list, const void* feature, const void* p, void*) { static volatile int calls; calls = calls + 1; return list && p ? 1u + static_cast<unsigned>(reinterpret_cast<size_t>(feature) & 1) : 0xBAD00005; }
BOOL WINAPI DllMain(HINSTANCE, DWORD, LPVOID) { return TRUE; }
#else
#include <d3d12.h>
#include <wrl/client.h>
#include <cstdio>
#include <cstring>
#include <string>
#include "sdk/vise.h"
#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxguid.lib")
template <class T> using Ptr = Microsoft::WRL::ComPtr<T>;
static ID3D12Resource *g_depth, *g_picture;
// Slots as VODKA found them in NVIDIA's own ("overloads in reverse order"), not as this compiler would put them.
static unsigned GetRes(void*, const char* n, ID3D12Resource** o) { if (!strcmp(n, "Depth") || !strcmp(n, "MotionVectors")) *o = g_depth; else if (!strcmp(n, "Output")) *o = g_picture; else return 0xBAD00005; return 1; }
static unsigned GetU(void*, const char* n, unsigned* o) { *o = strstr(n, "Width") ? 1920 : 1080; return 1; }
static unsigned GetF(void*, const char*, float* o) { *o = 1; return 1; }
static unsigned Wrong(void*, const char* n, void*) { printf("WRONG SLOT for %s\n", n); return 0xBAD00005; }
static void* table[17] = { Wrong, Wrong, Wrong, Wrong, Wrong, Wrong, Wrong, Wrong, Wrong, GetRes, Wrong, Wrong, GetU, Wrong, GetF, Wrong, Wrong };
static void* params[1] = { table };
static vise_event_fn on_event; static vise_hud_fn on_hud; static int canvases;
static void VISE_CALL Log(void*, vise_log_level_t, vise_str_view_t t) { printf("log: %.*s\n", (int)t.len, t.data); }
static vise_status_t VISE_CALL Sub(void*, vise_str_view_t, vise_event_fn f, void*, vise_handle_t* h) { on_event = f; h->id = 1; return VISE_OK; }
static vise_status_t VISE_CALL Un(void*, vise_handle_t) { return VISE_OK; }
static vise_status_t VISE_CALL Emit(void*, vise_str_view_t, vise_str_view_t t, uint32_t) { static std::string was; std::string is(t.data, t.len); if (is != was) printf("answers %s\n", (was = is).c_str()); return VISE_OK; }
static vise_status_t VISE_CALL Hud(void*, vise_hud_fn f, void*, vise_handle_t* h) { on_hud = f; h->id = 2; return VISE_OK; }
static uint32_t VISE_CALL Create(void*, uint32_t, uint32_t) { return ++canvases; }
static int32_t VISE_CALL Update(void*, uint32_t, const uint8_t*, size_t, uint32_t) { return 1; }
static int32_t VISE_CALL DrawIt(void*, uint32_t, float, float, float, float, float, float, float, float) { return 1; }
static void VISE_CALL Destroy(void*, uint32_t) {}
#define OK(x) do { const HRESULT hr_ = (x); if (FAILED(hr_)) { printf("line %d: 0x%08lX\n", __LINE__, hr_); return 1; } } while (0)
int main(int, char** v)
{
    const std::string dir = v[1];
    const HMODULE ngx = LoadLibraryA((dir + "\\_nvngx.dll").c_str());
    const auto evaluate = reinterpret_cast<unsigned (*)(void*, const void*, const void*, void*)>(GetProcAddress(ngx, "NVSDK_NGX_D3D12_EvaluateFeature")); // taken before the plugin loads, as VODKA does
    const HMODULE m = LoadLibraryA((dir + "\\vi-miku-fx.asi").c_str());
    if (!evaluate || !m) { printf("not loaded\n"); return 1; }
    vise_host_api_v1 host{}; host.size = sizeof(host); host.abi_major = VISE_ABI_MAJOR; host.abi_minor = VISE_ABI_MINOR;
    host.log = Log; host.subscribe_event = Sub; host.unsubscribe_event = Un; host.emit_event = Emit; host.register_hud = Hud; host.unregister_hud = Un;
    vise_plugin_info_v1 info{};
    if (reinterpret_cast<vise_status_t(VISE_CALL*)(const vise_host_api_v1*, vise_plugin_info_v1*)>(GetProcAddress(m, "vise_plugin_init"))(&host, &info) != VISE_OK) return 1;
    vise_draw_api_v1 d{}; d.size = sizeof(d); d.viewport_width = 1920; d.viewport_height = 1080; d.create_canvas = Create; d.update_canvas = Update; d.draw_canvas = DrawIt; d.destroy_canvas = Destroy;
    Ptr<ID3D12Debug> debug; OK(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))); debug->EnableDebugLayer();
    Ptr<ID3D12Device> dev; OK(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&dev)));
    Ptr<ID3D12InfoQueue> said; OK(dev.As(&said));
    Ptr<ID3D12CommandQueue> queue; const D3D12_COMMAND_QUEUE_DESC qd{}; OK(dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue)));
    Ptr<ID3D12CommandAllocator> alloc; OK(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc)));
    Ptr<ID3D12GraphicsCommandList> list; OK(dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc.Get(), nullptr, IID_PPV_ARGS(&list))); OK(list->Close());
    Ptr<ID3D12Fence> fence; OK(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)));
    D3D12_HEAP_PROPERTIES hp{ D3D12_HEAP_TYPE_DEFAULT }; D3D12_RESOURCE_DESC rd{}; rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; rd.Width = 1920; rd.Height = 1080; rd.DepthOrArraySize = 1; rd.MipLevels = 1; rd.SampleDesc.Count = 1;
    Ptr<ID3D12Resource> depth, picture, back;
    rd.Format = DXGI_FORMAT_R32_TYPELESS; OK(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, nullptr, IID_PPV_ARGS(&depth))); // zero: all far away
    rd.Format = DXGI_FORMAT_R11G11B10_FLOAT; rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS; OK(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&picture)));
    g_depth = depth.Get(); g_picture = picture.Get();
    hp.Type = D3D12_HEAP_TYPE_READBACK; D3D12_RESOURCE_DESC bd{}; bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; bd.Width = 7680ull * 1080; bd.Height = 1; bd.DepthOrArraySize = 1; bd.MipLevels = 1; bd.SampleDesc.Count = 1; bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    OK(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&back)));
    const auto lit = [&] { void* p; back->Map(0, nullptr, &p); int n = 0; for (int i = 0; i < 1920 * 1080; ++i) n += static_cast<unsigned*>(p)[i] != 0; back->Unmap(0, nullptr); return n; };
    char text[1500]; UINT64 done = 0;
    for (int i = 0; i < 120; ++i) {
        const float t = 6.0f + i / 60.0f;
        const int n = snprintf(text, sizeof(text), "{\"v\":[1,0,0,0,0,1,0,1,0,0,0,0,0.647,1.15,%f,0,0,150,-40,0,150,10,1,1,0,1,%f,900,10,160,12,0.8,0.6,0,0,0,0,0,0,1,0,0,0,0,1,0,1,0,0,0,0,3.9,315000]}", t, t - 5.4f);
        if (i == 0) { OK(list->Reset(alloc.Get(), nullptr)); evaluate(list.Get(), nullptr, params, nullptr); OK(list->Close()); Sleep(1500); } // the game runs for a while first
        if (i < 100) on_event(nullptr, { "vi_emotes:miku", 14 }, { text, (size_t)n });
        if (i == 100) Sleep(400); // the emote is over
        OK(alloc->Reset()); OK(list->Reset(alloc.Get(), nullptr));
        if (evaluate(list.Get(), nullptr, params, nullptr) != 1) printf("wrong result\n");
        D3D12_RESOURCE_BARRIER b{}; b.Transition = { picture.Get(), 0, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE }; list->ResourceBarrier(1, &b);
        D3D12_TEXTURE_COPY_LOCATION to{ back.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT }, from{ picture.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX }; to.PlacedFootprint.Footprint = { DXGI_FORMAT_R11G11B10_FLOAT, 1920, 1080, 1, 7680 }; list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
        std::swap(b.Transition.StateBefore, b.Transition.StateAfter); list->ResourceBarrier(1, &b);
        OK(list->Close()); ID3D12CommandList* l[] = { list.Get() }; queue->ExecuteCommandLists(1, l); queue->Signal(fence.Get(), ++done); while (fence->GetCompletedValue() < done) Sleep(0);
        on_hud(nullptr, &d);
        if (i == 0 || i == 99) printf("frame %d: %d pixels lit\n", i, lit());
        Sleep(16);
    }
    printf("%d canvases made, %llu messages from the checking layer, device 0x%08lX\n", canvases, said->GetNumStoredMessages(), dev->GetDeviceRemovedReason());
    for (UINT64 i = 0; i < said->GetNumStoredMessages() && i < 5; ++i) { SIZE_T len = 0; said->GetMessage(i, nullptr, &len); std::string b(len, 0); auto* q = reinterpret_cast<D3D12_MESSAGE*>(b.data()); said->GetMessage(i, q, &len); printf("  %.250s\n", q->pDescription); }
    reinterpret_cast<void(VISE_CALL*)(const vise_host_api_v1*)>(GetProcAddress(m, "vise_plugin_shutdown"))(&host);
    printf("stopped; DLSS still answers %u\n", evaluate(list.Get(), nullptr, params, nullptr));
}
#endif
