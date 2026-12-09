// Ray-traced lighting, step 5: RTAO into the engine's SSAO target. See rt_ao_x64.h.
#include "rt_ao_x64.h"

#include <windows.h>
#include <d3d9.h>
#include <cstdio>
#include <cstring>

#include "dxvk_interop_x64.h"
#include "../third_party/minhook/include/MinHook.h"
#include "mod_config.h"
#include "overlay_hud.h"
#include "rt_ao_filter_cs.h"
#include "rt_debug_cs.h"
#include "rt_debug_x64.h"
#include "rt_device_x64.h"
#include "rt_scene_x64.h"
#include "signature_scan.h"

extern void LogFromController(const char* msg); // dllmain.cpp

namespace {

void LogAo(const char* msg)
{
    char buf[700];
    sprintf_s(buf, "[rt-ao] %s", msg);
    LogFromController(buf);
}

// FUN_140196f50(view): the SSAO calc plus blur. Entry bytes from DumpSigBytes
// (re_notes/x64_migration/decomp_ssao_path_x64.txt); every RIP-relative operand and call is
// wildcarded, the 0xc target index and the view field offsets (+0x9fd) are kept.
constexpr const char* kSsaoCalcBlurSignature =
    "40 53 48 83 EC 30 48 8B D9 BA 0C 00 00 00 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 0F 10 05 ?? ?? ?? ?? "
    "BA 0C 00 00 00 48 8D 4C 24 20 0F 29 44 24 20 E8 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? "
    "48 8B 15 ?? ?? ?? ?? 48 8B 05 ?? ?? ?? ?? 48 89 82 C0 13 00 00 80 BB FD 09 00 00 00";

using SsaoCalcBlurFn = void(__fastcall*)(void* view);
SsaoCalcBlurFn g_origSsaoCalcBlur = nullptr;

// ---- GPU objects ---------------------------------------------------------------------------------

struct PushConstants
{
    float origin[4];
    float right[4];
    float up[4];
    float fwd[4];
    uint32_t dims[4];   // x = width, y = height, z = mode (5), w = frame number
    uint32_t params[4]; // x = rays per pixel, yz = geometry table address, w = denoise on
    uint32_t gi[4];     // xy = lightmap data address (0 = no bounce), z = bounce gain in percent
};

struct Gpu
{
    VkShaderModule traceModule = VK_NULL_HANDLE;
    VkShaderModule filterModule = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    VkPipelineLayout pipeLayout = VK_NULL_HANDLE;
    VkPipeline tracePipeline = VK_NULL_HANDLE;
    VkPipeline filterPipeline = VK_NULL_HANDLE;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    RtBufferX64 out;   // per pixel A8R8G8B8-ordered grey, copied into the engine's image
    RtBufferX64 gbuf;  // per pixel: normal+distance, then occlusion
    RtBufferX64 readback; // host-visible copy of the engine's own AO image (first few frames only)
    int width = 0, height = 0;
    bool ready = false;
};
Gpu g_gpu;
bool g_disabled = false; // a failure or timeout: stay off for the rest of the session
long long g_tickCount = 0;

bool CreatePipelines()
{
    const RtVulkanX64& rt = GetRtVulkanX64();

    VkShaderModuleCreateInfo smi = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    smi.codeSize = sizeof(kRtDebugCsSpirv);
    smi.pCode = kRtDebugCsSpirv;
    if (rt.createShaderModule(rt.device, &smi, nullptr, &g_gpu.traceModule) != VK_SUCCESS) {
        LogAo("vkCreateShaderModule failed for the trace shader.");
        return false;
    }
    smi.codeSize = sizeof(kRtAoFilterCsSpirv);
    smi.pCode = kRtAoFilterCsSpirv;
    if (rt.createShaderModule(rt.device, &smi, nullptr, &g_gpu.filterModule) != VK_SUCCESS) {
        LogAo("vkCreateShaderModule failed for the filter shader.");
        return false;
    }

    VkDescriptorSetLayoutBinding binds[3] = {};
    binds[0].binding = 0;
    binds[0].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
    binds[0].descriptorCount = 1;
    binds[0].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    binds[1].binding = 1;
    binds[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    binds[1].descriptorCount = 1;
    binds[1].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    binds[2].binding = 2;
    binds[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    binds[2].descriptorCount = 1;
    binds[2].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    VkDescriptorSetLayoutCreateInfo dsl = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    dsl.bindingCount = 3;
    dsl.pBindings = binds;
    if (rt.createDescriptorSetLayout(rt.device, &dsl, nullptr, &g_gpu.setLayout) != VK_SUCCESS) {
        LogAo("vkCreateDescriptorSetLayout failed.");
        return false;
    }

    VkPushConstantRange pcr = {};
    pcr.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    pcr.offset = 0;
    pcr.size = sizeof(PushConstants);
    VkPipelineLayoutCreateInfo pli = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    pli.setLayoutCount = 1;
    pli.pSetLayouts = &g_gpu.setLayout;
    pli.pushConstantRangeCount = 1;
    pli.pPushConstantRanges = &pcr;
    if (rt.createPipelineLayout(rt.device, &pli, nullptr, &g_gpu.pipeLayout) != VK_SUCCESS) {
        LogAo("vkCreatePipelineLayout failed.");
        return false;
    }

    VkComputePipelineCreateInfo cpi = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    cpi.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cpi.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    cpi.stage.pName = "main";
    cpi.layout = g_gpu.pipeLayout;
    cpi.stage.module = g_gpu.traceModule;
    VkResult vr = rt.createComputePipelines(rt.device, VK_NULL_HANDLE, 1, &cpi, nullptr, &g_gpu.tracePipeline);
    if (vr == VK_SUCCESS) {
        cpi.stage.module = g_gpu.filterModule;
        vr = rt.createComputePipelines(rt.device, VK_NULL_HANDLE, 1, &cpi, nullptr, &g_gpu.filterPipeline);
    }
    if (vr != VK_SUCCESS) {
        char buf[120];
        sprintf_s(buf, "vkCreateComputePipelines failed (VkResult=%d).", static_cast<int>(vr));
        LogAo(buf);
        return false;
    }

    VkDescriptorPoolSize sizes[2] = {};
    sizes[0].type = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
    sizes[0].descriptorCount = 1;
    sizes[1].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    sizes[1].descriptorCount = 2;
    VkDescriptorPoolCreateInfo dpi = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    dpi.maxSets = 1;
    dpi.poolSizeCount = 2;
    dpi.pPoolSizes = sizes;
    if (rt.createDescriptorPool(rt.device, &dpi, nullptr, &g_gpu.pool) != VK_SUCCESS) {
        LogAo("vkCreateDescriptorPool failed.");
        return false;
    }
    VkDescriptorSetAllocateInfo dai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    dai.descriptorPool = g_gpu.pool;
    dai.descriptorSetCount = 1;
    dai.pSetLayouts = &g_gpu.setLayout;
    if (rt.allocateDescriptorSets(rt.device, &dai, &g_gpu.set) != VK_SUCCESS) {
        LogAo("vkAllocateDescriptorSets failed.");
        return false;
    }
    return true;
}

// Pipelines once; the two buffers again whenever the target size changes.
bool EnsureGpu(int width, int height)
{
    const RtVulkanX64& rt = GetRtVulkanX64();
    if (!g_gpu.ready) {
        if (!CreatePipelines()) return false;
        g_gpu.ready = true;
    }
    if (g_gpu.width != width || g_gpu.height != height || !g_gpu.out.buffer) {
        // The previous frame's work has finished (every submission is waited on), so the old
        // buffers are free to go.
        RtDestroyBufferX64(g_gpu.readback);
        RtDestroyBufferX64(g_gpu.gbuf);
        RtDestroyBufferX64(g_gpu.out);
        const VkDeviceSize px = static_cast<VkDeviceSize>(width) * height;
        if (!RtCreateBufferX64(px * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT, false,
                g_gpu.out, "RTAO output"))
            return false;
        if (!RtCreateBufferX64(px * 32, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false, g_gpu.gbuf, "RTAO g-buffer"))
            return false;
        if (!RtCreateBufferX64(px * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true, g_gpu.readback, "RTAO readback"))
            return false;
        g_gpu.width = width;
        g_gpu.height = height;
    }
    (void)rt;
    return true;
}

void UpdateDescriptors(VkAccelerationStructureKHR tlas)
{
    const RtVulkanX64& rt = GetRtVulkanX64();
    VkWriteDescriptorSetAccelerationStructureKHR asw = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR };
    asw.accelerationStructureCount = 1;
    asw.pAccelerationStructures = &tlas;
    VkDescriptorBufferInfo bi = { g_gpu.out.buffer, 0, VK_WHOLE_SIZE };
    VkDescriptorBufferInfo gi = { g_gpu.gbuf.buffer, 0, VK_WHOLE_SIZE };
    VkWriteDescriptorSet w[3] = {};
    w[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[0].pNext = &asw;
    w[0].dstSet = g_gpu.set;
    w[0].dstBinding = 0;
    w[0].descriptorCount = 1;
    w[0].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
    w[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[1].dstSet = g_gpu.set;
    w[1].dstBinding = 1;
    w[1].descriptorCount = 1;
    w[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    w[1].pBufferInfo = &bi;
    w[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[2].dstSet = g_gpu.set;
    w[2].dstBinding = 2;
    w[2].descriptorCount = 1;
    w[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    w[2].pBufferInfo = &gi;
    rt.updateDescriptorSets(rt.device, 3, w, 0, nullptr);
}

struct RecordCtx
{
    PushConstants pc;
    VkImage image;
    VkImageLayout layout; // the layout the engine expects the image in before and after
    bool readBack;        // copy the engine's image out before overwriting it (diagnostic)
};

void ImageBarrier(const RtVulkanX64& rt, VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to,
                  VkAccessFlags srcAccess, VkAccessFlags dstAccess, VkPipelineStageFlags srcStage,
                  VkPipelineStageFlags dstStage)
{
    VkImageMemoryBarrier b = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    b.srcAccessMask = srcAccess;
    b.dstAccessMask = dstAccess;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    b.subresourceRange.baseMipLevel = 0;
    b.subresourceRange.levelCount = 1;
    b.subresourceRange.baseArrayLayer = 0;
    b.subresourceRange.layerCount = 1;
    rt.cmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &b);
}

void Record(VkCommandBuffer cmd, void* ctxPtr)
{
    const RtVulkanX64& rt = GetRtVulkanX64();
    RecordCtx* ctx = static_cast<RecordCtx*>(ctxPtr);
    const uint32_t gx = (ctx->pc.dims[0] + 7) / 8, gy = (ctx->pc.dims[1] + 7) / 8;

    if (ctx->readBack) {
        ImageBarrier(rt, cmd, ctx->image, ctx->layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_MEMORY_WRITE_BIT,
            VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkBufferImageCopy rb = {};
        rb.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        rb.imageSubresource.layerCount = 1;
        rb.imageExtent = { ctx->pc.dims[0], ctx->pc.dims[1], 1 };
        rt.cmdCopyImageToBuffer(cmd, ctx->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g_gpu.readback.buffer, 1, &rb);
        ImageBarrier(rt, cmd, ctx->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, ctx->layout, VK_ACCESS_TRANSFER_READ_BIT,
            VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    }
    rt.cmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_gpu.pipeLayout, 0, 1, &g_gpu.set, 0, nullptr);
    rt.cmdPushConstants(cmd, g_gpu.pipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(PushConstants), &ctx->pc);

    rt.cmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_gpu.tracePipeline);
    rt.cmdDispatch(cmd, gx, gy, 1);

    VkMemoryBarrier pass = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    pass.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    pass.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    rt.cmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1,
        &pass, 0, nullptr, 0, nullptr);

    rt.cmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_gpu.filterPipeline);
    rt.cmdDispatch(cmd, gx, gy, 1);

    // The engine's image goes to TRANSFER_DST for the copy and back to the layout it expects,
    // which DXVK's own tracking requires.
    VkMemoryBarrier toCopy = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    toCopy.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    toCopy.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    rt.cmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &toCopy,
        0, nullptr, 0, nullptr);
    ImageBarrier(rt, cmd, ctx->image, ctx->layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_ACCESS_MEMORY_WRITE_BIT,
        VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);

    VkBufferImageCopy region = {};
    region.bufferOffset = 0;
    region.bufferRowLength = 0;   // tightly packed
    region.bufferImageHeight = 0;
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.mipLevel = 0;
    region.imageSubresource.baseArrayLayer = 0;
    region.imageSubresource.layerCount = 1;
    region.imageExtent = { ctx->pc.dims[0], ctx->pc.dims[1], 1 };
    rt.cmdCopyBufferToImage(cmd, g_gpu.out.buffer, ctx->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

    ImageBarrier(rt, cmd, ctx->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, ctx->layout, VK_ACCESS_TRANSFER_WRITE_BIT,
        VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
}

bool IsFourByteUnorm(VkFormat f)
{
    return f == VK_FORMAT_B8G8R8A8_UNORM || f == VK_FORMAT_R8G8B8A8_UNORM;
}

// Runs right after the engine's SSAO calc + blur: whatever render target is bound now is the
// image the engine's apply pass will sample, so that is the one to overwrite.
void RunRtAo()
{
    if (g_disabled || !g_modConfig.rayTracingEnabled || !g_modConfig.rayTracedAO || !IsRayTracingAvailableX64())
        return;

    VkAccelerationStructureKHR tlas = VK_NULL_HANDLE;
    if (!RtGetSceneTlasX64(&tlas, nullptr) || !tlas) return;
    VkDeviceAddress table = 0;
    if (!RtGetSceneGeometryTableX64(&table)) return;

    IDirect3DDevice9* device = static_cast<IDirect3DDevice9*>(GetLastKnownRenderDevice());
    if (!device) return;
    const RtVulkanX64& rt = GetRtVulkanX64();
    if (RtQueryVkDeviceOfD3D9X64(device) != rt.device) return;

    RtCameraX64 cam = {};
    if (!RtGetEngineCameraX64(cam)) return;

    IDirect3DSurface9* surface = nullptr;
    if (FAILED(device->GetRenderTarget(0, &surface)) || !surface) return;
    ID3D9VkInteropTextureX64* interop = nullptr;
    HRESULT hr = surface->QueryInterface(IID_ID3D9VkInteropTexture_X64, reinterpret_cast<void**>(&interop));
    surface->Release();
    if (FAILED(hr) || !interop) return;
    VkImage image = VK_NULL_HANDLE;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImageCreateInfo info = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    hr = interop->GetVulkanImageInfo(&image, &layout, &info);
    interop->Release();
    if (FAILED(hr) || image == VK_NULL_HANDLE) return;

    static int s_logged = 0;
    if (s_logged < 4) {
        ++s_logged;
        char buf[300];
        sprintf_s(buf, "SSAO target after the engine's calc: %ux%u, VkFormat %d, samples %d, layout %d, usage 0x%X.",
            info.extent.width, info.extent.height, static_cast<int>(info.format), static_cast<int>(info.samples),
            static_cast<int>(layout), static_cast<unsigned>(info.usage));
        LogAo(buf);
    }
    if (info.samples != VK_SAMPLE_COUNT_1_BIT || info.mipLevels != 1 || info.arrayLayers != 1 ||
        !(info.usage & VK_IMAGE_USAGE_TRANSFER_DST_BIT) || !IsFourByteUnorm(info.format)) {
        g_disabled = true;
        LogAo("The bound target is not a single-sample 4-byte unorm image with transfer-dst usage, so it "
              "cannot be written from here; RTAO is off this session. (See the line above for what it is.)");
        return;
    }
    const int width = static_cast<int>(info.extent.width), height = static_cast<int>(info.extent.height);
    if (width < 64 || height < 64 || width > 8192 || height > 8192) return; // not a view-sized target

    if (!EnsureGpu(width, height)) { g_disabled = true; LogAo("RTAO setup failed; off for this session."); return; }
    UpdateDescriptors(tlas);

    const RtScalingX64 scaling = GetRtScalingX64();
    RecordCtx ctx = {};
    ctx.image = image;
    ctx.layout = layout;
    ctx.readBack = g_tickCount < 6 || (g_tickCount % 1800) == 0;
    memcpy(ctx.pc.origin, cam.origin, sizeof(float) * 3);
    ctx.pc.origin[3] = static_cast<float>(scaling.maxDistance);
    memcpy(ctx.pc.right, cam.right, sizeof(float) * 3);
    ctx.pc.right[3] = cam.tanX;
    memcpy(ctx.pc.up, cam.up, sizeof(float) * 3);
    ctx.pc.up[3] = cam.tanY;
    memcpy(ctx.pc.fwd, cam.fwd, sizeof(float) * 3);
    ctx.pc.fwd[3] = static_cast<float>(g_modConfig.rayTracingAORadius); // game units
    ctx.pc.dims[0] = static_cast<uint32_t>(width);
    ctx.pc.dims[1] = static_cast<uint32_t>(height);
    ctx.pc.dims[2] = 5;
    ctx.pc.dims[3] = static_cast<uint32_t>(g_tickCount);
    ctx.pc.params[0] = static_cast<uint32_t>(scaling.raysPerPixel);
    ctx.pc.params[1] = static_cast<uint32_t>(table);
    ctx.pc.params[2] = static_cast<uint32_t>(table >> 32);
    {
        VkDeviceAddress lm = 0;
        if (g_modConfig.rayTracedGI && g_modConfig.rayTracingGIBounce > 0 && RtGetSceneLightmapDataX64(&lm) && lm) {
            ctx.pc.gi[0] = static_cast<uint32_t>(lm);
            ctx.pc.gi[1] = static_cast<uint32_t>(lm >> 32);
            ctx.pc.gi[2] = static_cast<uint32_t>(g_modConfig.rayTracingGIBounce);
        }
    }
    ctx.pc.params[3] = (g_modConfig.rayTracingDenoiser ? 1u : 0u) | (static_cast<uint32_t>(g_modConfig.rayTracingAOStrength) << 8);

    LARGE_INTEGER f, t0, t1;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t0);
    const RtSubmitResultX64 r = RtSubmitAndWaitX64(device, Record, &ctx, "rt-ao", 2000);
    QueryPerformanceCounter(&t1);
    if (r != RtSubmitResultX64::Ok) {
        g_disabled = true; // a timeout means the GPU may still be writing: never touch the buffers again
        LogAo(r == RtSubmitResultX64::TimedOut ? "The AO pass timed out; RTAO off for this session."
                                                : "The AO pass submission failed; RTAO off for this session.");
        return;
    }

    if (ctx.readBack && g_gpu.readback.mapped) {
        // What the engine's own SSAO calc+blur left in the image (BGRA bytes). Tells whether this is the
        // AO target and what value means "unoccluded".
        const uint8_t* px = static_cast<const uint8_t*>(g_gpu.readback.mapped);
        const size_t n = static_cast<size_t>(width) * height;
        unsigned hist[8] = {};
        unsigned long long sumB = 0, sumG = 0, sumR = 0, sumA = 0;
        unsigned mn = 255, mx = 0;
        for (size_t i = 0; i < n; i += 7) {
            const uint8_t b = px[i * 4], g = px[i * 4 + 1], r = px[i * 4 + 2], a = px[i * 4 + 3];
            sumB += b; sumG += g; sumR += r; sumA += a;
            if (r < mn) mn = r;
            if (r > mx) mx = r;
            ++hist[r >> 5];
        }
        const unsigned long long cnt = (n + 6) / 7;
        char buf[420];
        sprintf_s(buf, "engine AO image before overwrite (sampled): mean B/G/R/A = %.0f/%.0f/%.0f/%.0f, R min %u max %u, "
            "R histogram by 32s: %u %u %u %u %u %u %u %u.",
            static_cast<double>(sumB) / cnt, static_cast<double>(sumG) / cnt, static_cast<double>(sumR) / cnt,
            static_cast<double>(sumA) / cnt, mn, mx, hist[0], hist[1], hist[2], hist[3], hist[4], hist[5], hist[6], hist[7]);
        LogAo(buf);
    }

    ++g_tickCount;
    if (g_tickCount <= 3 || (g_tickCount % 1800) == 0) {
        const double ms = static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0 / static_cast<double>(f.QuadPart);
        char buf[300];
        sprintf_s(buf, "frame %lld: %dx%d, %d ray(s)/pixel, %s, trace+filter+copy+wait %.2f ms.", g_tickCount, width,
            height, scaling.raysPerPixel, g_modConfig.rayTracingDenoiser ? "filtered" : "unfiltered", ms);
        LogAo(buf);
    }
}

void __fastcall Hook_SsaoCalcBlur(void* view)
{
    g_origSsaoCalcBlur(view);
    RunRtAo();
}

} // namespace

extern "C" void InstallRtAoHookX64()
{
    if (!g_modConfig.rayTracingEnabled || !g_modConfig.rayTracedAO) return;
    if (g_origSsaoCalcBlur) return;

    SigScan::Result r = SigScan::FindPatternInMainModule(kSsaoCalcBlurSignature);
    if (!r.found) {
        LogAo("FATAL: the SSAO calc+blur signature did not resolve; RTAO stays off (the engine's own SSAO is unchanged).");
        return;
    }
    void* target = reinterpret_cast<void*>(r.address);
    MH_STATUS s = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_SsaoCalcBlur),
        reinterpret_cast<void**>(&g_origSsaoCalcBlur));
    if (s == MH_OK) s = MH_EnableHook(target);
    if (s != MH_OK) {
        g_origSsaoCalcBlur = nullptr;
        char buf[160];
        sprintf_s(buf, "FATAL: MinHook failed on the SSAO calc+blur function (status %d); RTAO stays off.",
            static_cast<int>(s));
        LogAo(buf);
        return;
    }
    LogAo("SSAO calc+blur function hooked; the engine's AO image is replaced with the ray-traced result after it runs.");
}
