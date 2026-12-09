// Ray-traced lighting, step 3: the debug view. See rt_debug_x64.h.
#include "rt_debug_x64.h"

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "mod_config.h"
#include "rt_ao_filter_cs.h"
#include "rt_debug_cs.h"
#include "rt_device_x64.h"
#include "rt_scene_x64.h"

extern void LogFromController(const char* msg);                                   // dllmain.cpp
extern "C" bool GetEngineViewMatricesX64(float outView[16], float outProj[16], float outOrigin[3]); // streamline_camera_x64.cpp

namespace {

void LogDbg(const char* msg)
{
    char buf[700];
    sprintf_s(buf, "[rt-debug] %s", msg);
    LogFromController(buf);
}

// ---- Camera, captured at the engine's 3D boundary -----------------------------------------------

struct Camera
{
    bool valid = false;
    ULONGLONG stampMs = 0;
    float origin[3] = {};
    float right[3] = {}, up[3] = {}, fwd[3] = {};
    float tanX = 1.0f, tanY = 1.0f;
    float aspect = 16.0f / 9.0f;
};
Camera g_cam;
constexpr ULONGLONG kCameraMaxAgeMs = 250; // a frame or two; older means we're not in a 3D view

// ---- GPU objects ---------------------------------------------------------------------------------

struct Gpu
{
    VkShaderModule module = VK_NULL_HANDLE;
    VkShaderModule module2 = VK_NULL_HANDLE;   // AO filter
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    VkPipelineLayout pipeLayout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkPipeline pipeline2 = VK_NULL_HANDLE;     // AO filter
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    RtBufferX64 out;
    RtBufferX64 gbuf; // per pixel: normal+distance, then occlusion (mode 4)
    int width = 0, height = 0;
    bool ready = false;
};
Gpu g_gpu;
bool g_disabled = false;          // a failure or timeout: stay off for the rest of the session
std::vector<uint32_t> g_image;
int g_imageW = 0, g_imageH = 0;
bool g_imageFresh = false;
long long g_tickCount = 0;

struct PushConstants
{
    float origin[4];
    float right[4];
    float up[4];
    float fwd[4];
    uint32_t dims[4];
    uint32_t params[4]; // x = AO rays, yz = geometry table address (lo, hi)
    uint32_t gi[4];     // lightmap bounce: unused by the debug view (zero = off)
    uint32_t fc[4];     // per-frame constants: unused by the debug view (zero = no depth test, no history)
};

bool CreatePipeline()
{
    const RtVulkanX64& rt = GetRtVulkanX64();

    VkShaderModuleCreateInfo smi = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    smi.codeSize = sizeof(kRtDebugCsSpirv);
    smi.pCode = kRtDebugCsSpirv;
    if (rt.createShaderModule(rt.device, &smi, nullptr, &g_gpu.module) != VK_SUCCESS) {
        LogDbg("vkCreateShaderModule failed (the device may lack the RayQueryKHR shader capability).");
        return false;
    }

    VkShaderModuleCreateInfo smi2 = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    smi2.codeSize = sizeof(kRtAoFilterCsSpirv);
    smi2.pCode = kRtAoFilterCsSpirv;
    if (rt.createShaderModule(rt.device, &smi2, nullptr, &g_gpu.module2) != VK_SUCCESS) {
        LogDbg("vkCreateShaderModule failed for the AO filter.");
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
        LogDbg("vkCreateDescriptorSetLayout failed.");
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
        LogDbg("vkCreatePipelineLayout failed.");
        return false;
    }

    VkComputePipelineCreateInfo cpi = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    cpi.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cpi.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    cpi.stage.module = g_gpu.module;
    cpi.stage.pName = "main";
    cpi.layout = g_gpu.pipeLayout;
    VkResult vr = rt.createComputePipelines(rt.device, VK_NULL_HANDLE, 1, &cpi, nullptr, &g_gpu.pipeline);
    if (vr != VK_SUCCESS) {
        char buf[120];
        sprintf_s(buf, "vkCreateComputePipelines failed (VkResult=%d).", static_cast<int>(vr));
        LogDbg(buf);
        return false;
    }
    cpi.stage.module = g_gpu.module2;
    vr = rt.createComputePipelines(rt.device, VK_NULL_HANDLE, 1, &cpi, nullptr, &g_gpu.pipeline2);
    if (vr != VK_SUCCESS) {
        char buf[120];
        sprintf_s(buf, "vkCreateComputePipelines failed for the AO filter (VkResult=%d).", static_cast<int>(vr));
        LogDbg(buf);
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
        LogDbg("vkCreateDescriptorPool failed.");
        return false;
    }
    VkDescriptorSetAllocateInfo dai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    dai.descriptorPool = g_gpu.pool;
    dai.descriptorSetCount = 1;
    dai.pSetLayouts = &g_gpu.setLayout;
    if (rt.allocateDescriptorSets(rt.device, &dai, &g_gpu.set) != VK_SUCCESS) {
        LogDbg("vkAllocateDescriptorSets failed.");
        return false;
    }
    return true;
}

// Frees everything, in the order Vulkan requires. Only called when the GPU is idle.
void DestroyGpu()
{
    const RtVulkanX64& rt = GetRtVulkanX64();
    if (IsRayTracingAvailableX64()) {
        if (g_gpu.pool) rt.destroyDescriptorPool(rt.device, g_gpu.pool, nullptr);
        if (g_gpu.pipeline) rt.destroyPipeline(rt.device, g_gpu.pipeline, nullptr);
        if (g_gpu.pipeline2) rt.destroyPipeline(rt.device, g_gpu.pipeline2, nullptr);
        if (g_gpu.pipeLayout) rt.destroyPipelineLayout(rt.device, g_gpu.pipeLayout, nullptr);
        if (g_gpu.setLayout) rt.destroyDescriptorSetLayout(rt.device, g_gpu.setLayout, nullptr);
        if (g_gpu.module) rt.destroyShaderModule(rt.device, g_gpu.module, nullptr);
        if (g_gpu.module2) rt.destroyShaderModule(rt.device, g_gpu.module2, nullptr);
        RtDestroyBufferX64(g_gpu.gbuf);
        RtDestroyBufferX64(g_gpu.out);
    }
    g_gpu = Gpu{};
}

// Pipeline once; the output buffer again whenever the image size changes.
bool EnsureGpu(int width, int height)
{
    if (!g_gpu.ready) {
        if (!CreatePipeline()) { DestroyGpu(); return false; }
        g_gpu.ready = true;
    }
    if (g_gpu.width != width || g_gpu.height != height || !g_gpu.out.buffer) {
        RtDestroyBufferX64(g_gpu.gbuf);
        RtDestroyBufferX64(g_gpu.out);
        const VkDeviceSize bytes = static_cast<VkDeviceSize>(width) * height * 4;
        if (!RtCreateBufferX64(bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true, g_gpu.out, "debug view image"))
            return false;
        if (!RtCreateBufferX64(static_cast<VkDeviceSize>(width) * height * 32, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                false, g_gpu.gbuf, "debug view g-buffer"))
            return false;
        g_gpu.width = width;
        g_gpu.height = height;
        g_image.assign(static_cast<size_t>(width) * height, 0u);
    }
    return true;
}

struct RecordCtx
{
    PushConstants pc;
};

void Record(VkCommandBuffer cmd, void* ctxPtr)
{
    const RtVulkanX64& rt = GetRtVulkanX64();
    RecordCtx* ctx = static_cast<RecordCtx*>(ctxPtr);
    rt.cmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_gpu.pipeline);
    rt.cmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_gpu.pipeLayout, 0, 1, &g_gpu.set, 0, nullptr);
    rt.cmdPushConstants(cmd, g_gpu.pipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(PushConstants), &ctx->pc);
    rt.cmdDispatch(cmd, (ctx->pc.dims[0] + 7) / 8, (ctx->pc.dims[1] + 7) / 8, 1);
    if (ctx->pc.dims[2] == 4) {
        // Occlusion preview: filter the traced result in a second pass.
        VkMemoryBarrier pass = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
        pass.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        pass.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        rt.cmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0,
            1, &pass, 0, nullptr, 0, nullptr);
        rt.cmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_gpu.pipeline2);
        rt.cmdDispatch(cmd, (ctx->pc.dims[0] + 7) / 8, (ctx->pc.dims[1] + 7) / 8, 1);
    }
    VkMemoryBarrier mb = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    rt.cmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0,
        nullptr, 0, nullptr);
}

void UpdateDescriptors(VkAccelerationStructureKHR tlas)
{
    const RtVulkanX64& rt = GetRtVulkanX64();
    VkWriteDescriptorSetAccelerationStructureKHR asw = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR };
    asw.accelerationStructureCount = 1;
    asw.pAccelerationStructures = &tlas;
    VkDescriptorBufferInfo bi = {};
    bi.buffer = g_gpu.out.buffer;
    bi.offset = 0;
    bi.range = VK_WHOLE_SIZE;
    VkDescriptorBufferInfo gi = {};
    gi.buffer = g_gpu.gbuf.buffer;
    gi.offset = 0;
    gi.range = VK_WHOLE_SIZE;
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

} // namespace

// The engine's current perspective view as a camera. See the notes inside on why the origin
// comes from beside the matrices rather than from the view matrix.
static bool BuildEngineCamera(Camera& out, float* rawOrigin, float* rawProj)
{
    float v[16] = {}, p[16] = {}, origin[3] = {};
    if (!GetEngineViewMatricesX64(v, p, origin)) return false;

    // Row-vector convention: view = world * V, so the camera's right/up/forward
    // axes in world space are the COLUMNS of V's 3x3, and the camera position is
    // the point that maps to view-space zero.
    Camera c;
    const float col0[3] = { v[0], v[4], v[8] };
    const float col1[3] = { v[1], v[5], v[9] };
    const float col2[3] = { v[2], v[6], v[10] };
    const float t0 = v[12], t1 = v[13], t2 = v[14];
    // The engine's view matrix is camera-relative (its translation row is ~0), so
    // the position cannot be recovered from it. The origin the engine keeps next
    // to the matrices (GfxViewParms +0x100) is the real camera position; fall back
    // to the matrix-derived one only if that read failed or the matrix does carry
    // a translation.
    const bool cameraRelative = (t0 * t0 + t1 * t1 + t2 * t2) < 1.0f;
    const bool haveOrigin = (origin[0] != 0.0f || origin[1] != 0.0f || origin[2] != 0.0f);
    for (int k = 0; k < 3; ++k) {
        c.right[k] = col0[k];
        c.up[k] = col1[k];
        c.fwd[k] = col2[k];
        c.origin[k] = (cameraRelative && haveOrigin) ? origin[k]
                                                     : -(t0 * col0[k] + t1 * col1[k] + t2 * col2[k]);
    }
    c.tanX = 1.0f / p[0];
    c.tanY = 1.0f / p[5];
    c.aspect = p[5] / p[0];
    c.stampMs = GetTickCount64();
    c.valid = true;
    out = c;
    if (rawOrigin) memcpy(rawOrigin, origin, sizeof(float) * 3);
    if (rawProj) { rawProj[0] = p[8]; rawProj[1] = p[9]; }
    return true;
}

bool RtGetEngineCameraX64(RtCameraX64& out)
{
    Camera c;
    if (!BuildEngineCamera(c, nullptr, nullptr)) return false;
    memcpy(out.origin, c.origin, sizeof(out.origin));
    memcpy(out.right, c.right, sizeof(out.right));
    memcpy(out.up, c.up, sizeof(out.up));
    memcpy(out.fwd, c.fwd, sizeof(out.fwd));
    out.tanX = c.tanX;
    out.tanY = c.tanY;
    out.aspect = c.aspect;
    return true;
}

extern "C" void RtDebugCaptureCameraX64()
{
    if (g_modConfig.rayTracingDebugView <= 0 || g_disabled || !IsRayTracingAvailableX64()) return;

    float origin[3] = {}, projOff[2] = {};
    Camera c;
    if (!BuildEngineCamera(c, origin, projOff)) return;
    g_cam = c;

    static int s_logged = 0;
    if (s_logged < 3) {
        ++s_logged;
        char buf[600];
        sprintf_s(buf, "camera: pos=(%.1f, %.1f, %.1f) engine origin=(%.1f, %.1f, %.1f) tanX=%.3f tanY=%.3f "
            "aspect=%.3f proj offsets p8=%.4f p9=%.4f. pos and engine origin should match.",
            c.origin[0], c.origin[1], c.origin[2], origin[0], origin[1], origin[2], c.tanX, c.tanY, c.aspect,
            projOff[0], projOff[1]);
        LogDbg(buf);
    }
}

extern "C" void RtDebugFrameTickX64(void* d3d9Device)
{
    g_imageFresh = false;
    const int mode = g_modConfig.rayTracingDebugView;
    if (mode <= 0 || g_disabled || !d3d9Device || !IsRayTracingAvailableX64()) return;
    if (!g_cam.valid || GetTickCount64() - g_cam.stampMs > kCameraMaxAgeMs) return;
    VkAccelerationStructureKHR tlas = VK_NULL_HANDLE;
    if (!RtGetSceneTlasX64(&tlas, nullptr) || !tlas) return;
    const RtVulkanX64& rt = GetRtVulkanX64();
    if (RtQueryVkDeviceOfD3D9X64(d3d9Device) != rt.device) return;
    VkDeviceAddress table = 0;
    if (!RtGetSceneGeometryTableX64(&table)) return;

    const int height = 360;
    int width = static_cast<int>(height * g_cam.aspect + 0.5f);
    if (width < 64) width = 64;
    if (width > 1024) width = 1024;
    if (!EnsureGpu(width, height)) { g_disabled = true; LogDbg("Debug view setup failed; off for this session."); return; }

    UpdateDescriptors(tlas);

    RecordCtx ctx = {};
    memcpy(ctx.pc.origin, g_cam.origin, sizeof(float) * 3);
    ctx.pc.origin[3] = static_cast<float>(g_modConfig.rayTracingMaxDistance);
    memcpy(ctx.pc.right, g_cam.right, sizeof(float) * 3);
    ctx.pc.right[3] = g_cam.tanX;
    memcpy(ctx.pc.up, g_cam.up, sizeof(float) * 3);
    ctx.pc.up[3] = g_cam.tanY;
    memcpy(ctx.pc.fwd, g_cam.fwd, sizeof(float) * 3);
    ctx.pc.fwd[3] = 150.0f; // AO radius, game units
    ctx.pc.dims[0] = static_cast<uint32_t>(width);
    ctx.pc.dims[1] = static_cast<uint32_t>(height);
    ctx.pc.dims[2] = static_cast<uint32_t>(mode);
    ctx.pc.dims[3] = static_cast<uint32_t>(g_tickCount);
    ctx.pc.params[0] = static_cast<uint32_t>(g_modConfig.rayTracingRaysPerPixel);
    ctx.pc.params[1] = static_cast<uint32_t>(table);
    ctx.pc.params[2] = static_cast<uint32_t>(table >> 32);

    LARGE_INTEGER f, t0, t1;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t0);
    const RtSubmitResultX64 r = RtSubmitAndWaitX64(d3d9Device, Record, &ctx, "rt-debug", 2000);
    QueryPerformanceCounter(&t1);
    if (r != RtSubmitResultX64::Ok) {
        // A timeout means the GPU may still be writing the buffer: never touch or free it again.
        g_disabled = true;
        LogDbg(r == RtSubmitResultX64::TimedOut ? "The trace timed out; debug view off for this session."
                                                 : "The trace submission failed; debug view off for this session.");
        return;
    }

    memcpy(g_image.data(), g_gpu.out.mapped, g_image.size() * sizeof(uint32_t));
    g_imageW = width;
    g_imageH = height;
    g_imageFresh = true;

    ++g_tickCount;
    if (g_tickCount <= 3 || (g_tickCount % 1800) == 0) {
        size_t hits = 0;
        for (uint32_t px : g_image) if (px >> 24) ++hits; // in mode 4 this counts shaded (occluded) pixels
        const double ms = static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0 / static_cast<double>(f.QuadPart);
        char buf[300];
        sprintf_s(buf, "frame %lld: %dx%d, mode %d, %.1f%% of rays hit geometry, trace+readback %.2f ms.",
            g_tickCount, width, height, mode, 100.0 * static_cast<double>(hits) / static_cast<double>(g_image.size()), ms);
        LogDbg(buf);
    }
}

bool RtDebugGetImageX64(const uint32_t** pixels, int* width, int* height)
{
    if (!g_imageFresh || g_image.empty()) return false;
    if (pixels) *pixels = g_image.data();
    if (width) *width = g_imageW;
    if (height) *height = g_imageH;
    return true;
}
