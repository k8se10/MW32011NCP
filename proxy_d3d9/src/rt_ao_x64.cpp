// Ray-traced lighting, step 5: RTAO into the engine's SSAO target. See rt_ao_x64.h.
#include <algorithm>
#include "rt_ao_x64.h"

#include <windows.h>
#include <d3d9.h>
#include <cstdio>
#include <cstring>
#include <cmath>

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
extern "C" void* GetEngineFloatZSurfaceX64();   // streamline_resources_x64.cpp: the engine's linear depth surface

// Dome's depth-aware dust pass (overlay_hud.cpp) needs the main scene camera, which is only valid while
// the main view is being drawn: the SSAO pass below runs for that view only, so it is captured here.
RtCameraX64 g_dustSceneCam = {};
ULONGLONG g_dustSceneCamStampMs = 0;
bool g_pluginSceneAccess = false; // a plugin asked for the scene camera and depth

extern "C" void RtGiMarkCompositedX64();          // overlay_hud.cpp (2026-12-13)
extern "C" void InstallRtAoHookX64();             // below
extern "C" void InstallSceneTriggerHookX64();     // analog_input_hooks_x64.cpp
extern "C" void* GetFrameSceneColorSurfaceX64();  // streamline_resources_x64.cpp
extern "C" void* GetFrameDepthSurfaceX64(int index);
extern "C" void* RtGetWeaponDepthSurfaceX64();      // viewmodel_mask_x64.cpp
extern "C" void RtDescribeWeaponDepthX64(char* out, size_t size);
extern "C" bool GetEngineViewMatricesX64(float outView[16], float outProj[16], float outOrigin[3]); // streamline_camera_x64.cpp
extern "C" bool IsMenuActiveX64_Exported();       // analog_input_hooks_x64.cpp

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
    uint32_t fc[4];     // xy = FrameConstsGpu address
};

// Per-frame constants and scratch shared with the shaders (std430 layout, see rt_debug.comp).
struct FrameConstsGpu
{
    float prevOrigin[4];
    float prevRight[4]; // w = tan(fovX / 2)
    float prevUp[4];    // w = tan(fovY / 2)
    float prevFwd[4];
    uint32_t hdr[4];    // flags (1 depth image, 2 depth scale calibrated, 4 history valid, 8 show skipped), size, scale bits, blend bits
    uint32_t hist[4];   // xy = history written this frame, zw = history from last frame
    uint32_t dptr[4];   // xy = engine depth copy
    uint32_t foreignCount, testedCount, giLo, giHi; // gi* = address of the coloured GI buffers (0 = off)
    uint32_t ratio[256];
    float sunDir[4];       // xyz = unit vector toward the sun (RT sun shadows)
    uint32_t sunAddr[4];   // xy = address of the sun visibility buffer (0 = off)
    float mask[4];         // weapon mask: proj[10], proj[14], 1 = 24-bit hardware depth
    uint32_t maskCount[4]; // [0] = sampled pixels the mask kept out of the composite
    float jitter[4];       // xy = this frame's sub-pixel ray offset in trace pixels (anti-aliasing with the history)
};
static_assert(sizeof(FrameConstsGpu) == 1232, "must match the shader block");
constexpr uint32_t kFlagDepth = 1, kFlagScale = 2, kFlagHistory = 4, kFlagShowSkipped = 8;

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
    RtBufferX64 fc;       // FrameConstsGpu, host-visible (the shaders add to its counters)
    RtBufferX64 hist[2];  // temporal history, vec2 (filtered occlusion, view z) per pixel; ping-pong
    RtBufferX64 depth;    // copy of the engine's linear depth image (float per pixel)
    RtBufferX64 sun;      // RT sun shadows: one A8R8G8B8 word per pixel (white = lit, black = shadowed), copied to the sun texture
    RtBufferX64 hwDepth;  // copy of the scene depth-stencil's depth aspect (weapon mask)
    RtBufferX64 scene;    // copy of the scene colour for the in-place composite
    RtBufferX64 gi;       // coloured GI: per pixel one raw word (trace), then one filtered A8R8G8B8 word (copied to the GI texture)
    VkQueryPool timing = VK_NULL_HANDLE; // 4 GPU timestamps around the passes, diagnostic (null if unsupported)
    int depthW = 0, depthH = 0;
    int width = 0, height = 0;
    bool ready = false;
};
Gpu g_gpu;
bool g_disabled = false;
VkDeviceSize g_sceneBytes = 0; // size of g_gpu.scene
bool g_exactMaskBad = false;    // the weapon-only depth copy proved not to be weapon-only // a failure or timeout: stay off for the rest of the session
long long g_tickCount = 0;

// Temporal state carried between frames.
RtCameraX64 g_prevCam = {};
bool g_prevValid = false;
VkAccelerationStructureKHR g_prevTlas = VK_NULL_HANDLE;
int g_histCur = 0;          // which hist buffer this frame writes
long long g_histFrames = 0; // frames in a row the history was usable
float g_depthScale = 0.0f;  // engine depth / traced depth, calibrated from last frame's histogram; 0 = unknown
float g_foreignFraction = 0.0f;
float g_calibConfidence = 0.0f;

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
        RtDestroyBufferX64(g_gpu.gi);
        RtDestroyBufferX64(g_gpu.hist[0]);
        RtDestroyBufferX64(g_gpu.hist[1]);
        g_prevValid = false;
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
        for (int i = 0; i < 2; ++i) {
            if (!RtCreateBufferX64(px * 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                    false, g_gpu.hist[i], "RTAO history"))
                return false;
        }
        g_gpu.width = width;
        g_gpu.height = height;
    }
    (void)rt;
    if (!g_gpu.fc.buffer) {
        if (!RtCreateBufferX64(sizeof(FrameConstsGpu), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                true, g_gpu.fc, "RTAO frame constants"))
            return false;
    }
    return true;
}

// (Re)creates the depth copy buffer to match the engine's depth image.
bool EnsureDepthBuffer(int w, int h)
{
    if (g_gpu.depth.buffer && g_gpu.depthW == w && g_gpu.depthH == h) return true;
    RtDestroyBufferX64(g_gpu.depth);
    g_gpu.depthW = g_gpu.depthH = 0;
    if (!RtCreateBufferX64(static_cast<VkDeviceSize>(w) * h * 4,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
            false, g_gpu.depth, "RTAO depth copy"))
        return false;
    g_gpu.depthW = w;
    g_gpu.depthH = h;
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
    bool timed = false;   // write GPU timestamps this frame
    VkImage depthImage = VK_NULL_HANDLE; // the engine's linear depth image, copied into g_gpu.depth first
    VkImageLayout depthLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    uint32_t depthW = 0, depthH = 0;
    VkImage giImage = VK_NULL_HANDLE;    // the coloured GI texture the filtered result is copied into (null = GI off)
    VkImageLayout giLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImage sunImage = VK_NULL_HANDLE;   // the sun visibility texture the trace result is copied into (null = sun shadows off)
    VkImageLayout sunLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    bool sunPass = false;       // a second dispatch (mode 6, sun visibility only)
    PushConstants pcSun = {};
    VkImage hwDepthImage = VK_NULL_HANDLE; // the scene's depth-stencil, for the composite's weapon mask (null = no mask)
    VkImageLayout hwDepthLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImageAspectFlags hwDepthAspects = 0;
    VkImage sceneImage = VK_NULL_HANDLE; // the engine's scene colour, composited in place by mode 7 (null = no composite here)
    VkImageLayout sceneLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    PushConstants pcComp = {};
    bool skipEngineCopy = false; // reduced-resolution trace for the composite: the engine's own (empty) AO image is left alone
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

void RecordSunCopy(const RtVulkanX64& rt, VkCommandBuffer cmd, RecordCtx* ctx)
{
    if (ctx->sunImage) {
        ImageBarrier(rt, cmd, ctx->sunImage, ctx->sunLayout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_ACCESS_MEMORY_WRITE_BIT,
            VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkBufferImageCopy sr = {};
        sr.bufferOffset = 0;
        sr.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        sr.imageSubresource.layerCount = 1;
        sr.imageExtent = { ctx->pc.dims[0], ctx->pc.dims[1], 1 };
        rt.cmdCopyBufferToImage(cmd, g_gpu.sun.buffer, ctx->sunImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &sr);
        ImageBarrier(rt, cmd, ctx->sunImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, ctx->sunLayout, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    }
}

// The AO/GI composite on the scene colour itself: image -> buffer, compute (mode 7), buffer -> image. No D3D9 state of the
// engine's is involved, which the D3D9 draw it replaces could not avoid.
void RecordSceneComposite(const RtVulkanX64& rt, VkCommandBuffer cmd, RecordCtx* ctx)
{
    ImageBarrier(rt, cmd, ctx->sceneImage, ctx->sceneLayout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_MEMORY_WRITE_BIT,
        VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkBufferImageCopy r = {};
    r.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    r.imageSubresource.layerCount = 1;
    r.imageExtent = { ctx->pcComp.dims[0], ctx->pcComp.dims[1], 1 };
    rt.cmdCopyImageToBuffer(cmd, ctx->sceneImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g_gpu.scene.buffer, 1, &r);
    if (ctx->hwDepthImage) {
        VkImageMemoryBarrier b = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = ctx->hwDepthImage;
        b.subresourceRange.aspectMask = ctx->hwDepthAspects;
        b.subresourceRange.levelCount = 1;
        b.subresourceRange.layerCount = 1;
        b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        b.oldLayout = ctx->hwDepthLayout;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        rt.cmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
        VkBufferImageCopy dr = r;
        dr.imageSubresource.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        rt.cmdCopyImageToBuffer(cmd, ctx->hwDepthImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g_gpu.hwDepth.buffer, 1, &dr);
        b.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        b.newLayout = ctx->hwDepthLayout;
        rt.cmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
    }
    VkMemoryBarrier toCompute = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    toCompute.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    toCompute.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    rt.cmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &toCompute,
        0, nullptr, 0, nullptr);
    rt.cmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_gpu.filterPipeline);
    rt.cmdPushConstants(cmd, g_gpu.pipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(PushConstants), &ctx->pcComp);
    rt.cmdDispatch(cmd, (ctx->pcComp.dims[0] + 7) / 8, (ctx->pcComp.dims[1] + 7) / 8, 1);
    VkMemoryBarrier back = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    back.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    back.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    rt.cmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &back,
        0, nullptr, 0, nullptr);
    ImageBarrier(rt, cmd, ctx->sceneImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    rt.cmdCopyBufferToImage(cmd, g_gpu.scene.buffer, ctx->sceneImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
    ImageBarrier(rt, cmd, ctx->sceneImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, ctx->sceneLayout, VK_ACCESS_TRANSFER_WRITE_BIT,
        VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
}

void Record(VkCommandBuffer cmd, void* ctxPtr)
{
    const RtVulkanX64& rt = GetRtVulkanX64();
    RecordCtx* ctx = static_cast<RecordCtx*>(ctxPtr);
    const uint32_t gx = (ctx->pc.dims[0] + 7) / 8, gy = (ctx->pc.dims[1] + 7) / 8;
    if (ctx->timed) {
        rt.cmdResetQueryPool(cmd, g_gpu.timing, 0, 4);
        rt.cmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, g_gpu.timing, 0);
    }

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
    if (ctx->depthImage) {
        ImageBarrier(rt, cmd, ctx->depthImage, ctx->depthLayout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkBufferImageCopy dc = {};
        dc.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        dc.imageSubresource.layerCount = 1;
        dc.imageExtent = { ctx->depthW, ctx->depthH, 1 };
        rt.cmdCopyImageToBuffer(cmd, ctx->depthImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g_gpu.depth.buffer, 1, &dc);
        ImageBarrier(rt, cmd, ctx->depthImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, ctx->depthLayout,
            VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
        VkMemoryBarrier db = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
        db.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        db.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        rt.cmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &db,
            0, nullptr, 0, nullptr);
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

    if (ctx->sunPass) {
        // Sun visibility only: same bound pipeline, mode 6 push constants.
        rt.cmdPushConstants(cmd, g_gpu.pipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(PushConstants), &ctx->pcSun);
        rt.cmdDispatch(cmd, gx, gy, 1);
        rt.cmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1,
            &pass, 0, nullptr, 0, nullptr);
        rt.cmdPushConstants(cmd, g_gpu.pipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(PushConstants), &ctx->pc);
    }
    if (ctx->timed) rt.cmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, g_gpu.timing, 1);
    rt.cmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g_gpu.filterPipeline);
    rt.cmdDispatch(cmd, gx, gy, 1);
    if (ctx->timed) rt.cmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, g_gpu.timing, 2);

    // The engine's image goes to TRANSFER_DST for the copy and back to the layout it expects,
    // which DXVK's own tracking requires.
    VkMemoryBarrier toCopy = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    toCopy.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    toCopy.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    rt.cmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &toCopy,
        0, nullptr, 0, nullptr);
    if (!ctx->skipEngineCopy) {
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

    if (ctx->giImage) {
        // Filtered coloured GI (second half of the GI buffer) into its own texture.
        ImageBarrier(rt, cmd, ctx->giImage, ctx->giLayout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_ACCESS_MEMORY_WRITE_BIT,
            VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkBufferImageCopy gr = {};
        gr.bufferOffset = static_cast<VkDeviceSize>(ctx->pc.dims[0]) * ctx->pc.dims[1] * 4;
        gr.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        gr.imageSubresource.layerCount = 1;
        gr.imageExtent = { ctx->pc.dims[0], ctx->pc.dims[1], 1 };
        rt.cmdCopyBufferToImage(cmd, g_gpu.gi.buffer, ctx->giImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &gr);
        ImageBarrier(rt, cmd, ctx->giImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, ctx->giLayout, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    }
    RecordSunCopy(rt, cmd, ctx);
    if (ctx->sceneImage) RecordSceneComposite(rt, cmd, ctx);
    if (ctx->timed) rt.cmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g_gpu.timing, 3);
}

bool IsFourByteUnorm(VkFormat f)
{
    return f == VK_FORMAT_B8G8R8A8_UNORM || f == VK_FORMAT_R8G8B8A8_UNORM;
}

// The engine's FLOAT_Z surface is a raw pointer captured earlier; a device reset in between could have
// freed it, so the interface query is guarded.
bool QueryInteropGuarded(void* surface, ID3D9VkInteropTextureX64** out)
{
    __try {
        return SUCCEEDED(static_cast<IDirect3DSurface9*>(surface)->QueryInterface(IID_ID3D9VkInteropTexture_X64,
            reinterpret_cast<void**>(out))) && *out;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *out = nullptr;
        return false;
    }
}

// The Vulkan image behind the engine's linear depth target, if it is a plain 1-sample R32F image we can copy from.
bool GetEngineDepthImage(VkImage* image, VkImageLayout* layout, uint32_t* w, uint32_t* h)
{
    void* surf = GetEngineFloatZSurfaceX64();
    if (!surf) return false;
    ID3D9VkInteropTextureX64* interop = nullptr;
    if (!QueryInteropGuarded(surf, &interop)) return false;
    VkImageCreateInfo info = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    HRESULT hr = interop->GetVulkanImageInfo(image, layout, &info);
    interop->Release();
    if (FAILED(hr) || *image == VK_NULL_HANDLE) return false;
    static int s_logged = 0;
    if (s_logged < 2) {
        ++s_logged;
        char buf[240];
        sprintf_s(buf, "engine depth image: %ux%u, VkFormat %d, samples %d, mips %u, usage 0x%X.", info.extent.width,
            info.extent.height, static_cast<int>(info.format), static_cast<int>(info.samples), info.mipLevels,
            static_cast<unsigned>(info.usage));
        LogAo(buf);
    }
    if (info.format != VK_FORMAT_R32_SFLOAT || info.samples != VK_SAMPLE_COUNT_1_BIT || info.mipLevels != 1 ||
        info.arrayLayers != 1 || !(info.usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) || info.extent.width < 64 ||
        info.extent.height < 64 || info.extent.width > 8192 || info.extent.height > 8192)
        return false;
    *w = info.extent.width;
    *h = info.extent.height;
    return true;
}

// ---- Coloured GI texture --------------------------------------------------------------------------
// The filtered bounce light is copied each frame into a D3D9 texture of our own (same size as the SSAO
// target), which the composite pass in overlay_hud.cpp samples and adds to the lit picture.
IDirect3DTexture9* g_giTex = nullptr;
IDirect3DDevice9* g_giDevice = nullptr;
int g_giTexW = 0, g_giTexH = 0;
ULONGLONG g_giStampMs = 0;

bool EnsureGiBuffer(int width, int height)
{
    if (g_gpu.gi.buffer) return true;
    return RtCreateBufferX64(static_cast<VkDeviceSize>(width) * height * 8,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
        false, g_gpu.gi, "RTGI buffer");
}

bool EnsureGiTexture(IDirect3DDevice9* device, int width, int height, VkImage* image, VkImageLayout* layout)
{
    if (!g_giTex || g_giDevice != device || g_giTexW != width || g_giTexH != height) {
        if (g_giTex) { g_giTex->Release(); g_giTex = nullptr; }
        IDirect3DTexture9* tex = nullptr;
        if (FAILED(device->CreateTexture(width, height, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &tex, nullptr)) || !tex) {
            LogAo("Could not create the coloured GI texture; coloured GI is off this frame.");
            return false;
        }
        g_giTex = tex;
        g_giDevice = device;
        g_giTexW = width;
        g_giTexH = height;
        IDirect3DSurface9* s0 = nullptr;
        if (SUCCEEDED(tex->GetSurfaceLevel(0, &s0)) && s0) {
            device->ColorFill(s0, nullptr, 0); // a defined image before the first copy
            s0->Release();
        }
        char buf[120];
        sprintf_s(buf, "Coloured GI texture created: %dx%d.", width, height);
        LogAo(buf);
    }
    IDirect3DSurface9* surf = nullptr;
    if (FAILED(g_giTex->GetSurfaceLevel(0, &surf)) || !surf) return false;
    ID3D9VkInteropTextureX64* interop = nullptr;
    HRESULT hr = surf->QueryInterface(IID_ID3D9VkInteropTexture_X64, reinterpret_cast<void**>(&interop));
    surf->Release();
    if (FAILED(hr) || !interop) return false;
    VkImageCreateInfo info = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    hr = interop->GetVulkanImageInfo(image, layout, &info);
    interop->Release();
    if (FAILED(hr) || *image == VK_NULL_HANDLE) return false;
    return info.samples == VK_SAMPLE_COUNT_1_BIT && info.mipLevels == 1 && info.arrayLayers == 1 &&
           (info.usage & VK_IMAGE_USAGE_TRANSFER_DST_BIT) && IsFourByteUnorm(info.format);
}

// ---- Sun visibility texture (RT sun shadows) --------------------------------------------------------
IDirect3DTexture9* g_sunTex = nullptr;
IDirect3DDevice9* g_sunDevice = nullptr;
int g_sunTexW = 0, g_sunTexH = 0;
int g_sunMainW = 0, g_sunMainH = 0; // the engine image the trace was sized from (its aspect identifies the main view)
ULONGLONG g_sunStampMs = 0;
float g_sunDir[3] = {};
RtCameraX64 g_sunTraceCam = {};   // the camera the current sun visibility texture was traced from
bool g_sunTraceCamValid = false;
bool g_sunDirKnown = false;

bool EnsureSunBuffer(int width, int height)
{
    if (g_gpu.sun.buffer) return true;
    return RtCreateBufferX64(static_cast<VkDeviceSize>(width) * height * 4,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
        false, g_gpu.sun, "RT sun visibility buffer");
}

bool EnsureSunTexture(IDirect3DDevice9* device, int width, int height, VkImage* image, VkImageLayout* layout)
{
    if (!g_sunTex || g_sunDevice != device || g_sunTexW != width || g_sunTexH != height) {
        if (g_sunTex) { g_sunTex->Release(); g_sunTex = nullptr; }
        IDirect3DTexture9* tex = nullptr;
        if (FAILED(device->CreateTexture(width, height, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &tex, nullptr)) || !tex) {
            LogAo("Could not create the sun visibility texture; RT sun shadows are off this frame.");
            return false;
        }
        g_sunTex = tex;
        g_sunDevice = device;
        g_sunTexW = width;
        g_sunTexH = height;
        IDirect3DSurface9* s0 = nullptr;
        if (SUCCEEDED(tex->GetSurfaceLevel(0, &s0)) && s0) {
            device->ColorFill(s0, nullptr, 0xFFFFFFFFu); // fully lit until the first trace lands
            s0->Release();
        }
        char buf[120];
        sprintf_s(buf, "Sun visibility texture created: %dx%d (%.1f MB).", width, height, width * height * 4.0 / 1048576.0);
        LogAo(buf);
    }
    IDirect3DSurface9* surf = nullptr;
    if (FAILED(g_sunTex->GetSurfaceLevel(0, &surf)) || !surf) return false;
    ID3D9VkInteropTextureX64* interop = nullptr;
    HRESULT hr = surf->QueryInterface(IID_ID3D9VkInteropTexture_X64, reinterpret_cast<void**>(&interop));
    surf->Release();
    if (FAILED(hr) || !interop) return false;
    VkImageCreateInfo info = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    hr = interop->GetVulkanImageInfo(image, layout, &info);
    interop->Release();
    if (FAILED(hr) || *image == VK_NULL_HANDLE) return false;
    return info.samples == VK_SAMPLE_COUNT_1_BIT && info.mipLevels == 1 && info.arrayLayers == 1 &&
           (info.usage & VK_IMAGE_USAGE_TRANSFER_DST_BIT) && IsFourByteUnorm(info.format);
}

// Runs right after the engine's SSAO calc + blur: whatever render target is bound now is the
// image the engine's apply pass will sample, so that is the one to overwrite.
// Weapon mask for the composite: the depth-stencil surface bound this frame that has the scene's size, plus the two
// projection terms that turn a world distance into a hardware depth value.
void PrepareWeaponMask(RecordCtx& ctx, uint32_t width, uint32_t height)
{
    float v[16] = {}, p[16] = {}, origin[3] = {};
    if (!GetEngineViewMatricesX64(v, p, origin) || !g_gpu.fc.mapped || p[14] >= 0.0f) return;
    // Index -1: the weapon-only copy taken right after the viewmodel list (exact silhouette). Only if that is missing, or
    // turned out not to be weapon-only, fall back to the scene depth with a distance threshold.
    for (int i = g_exactMaskBad ? 0 : -1; i < 4; ++i) {
        void* surf = i < 0 ? RtGetWeaponDepthSurfaceX64() : GetFrameDepthSurfaceX64(i);
        ID3D9VkInteropTextureX64* interop = nullptr;
        if (!surf || !QueryInteropGuarded(surf, &interop)) continue;
        VkImage image = VK_NULL_HANDLE;
        VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
        VkImageCreateInfo info = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
        const HRESULT hr = interop->GetVulkanImageInfo(&image, &layout, &info);
        interop->Release();
        const bool is24 = info.format == VK_FORMAT_D24_UNORM_S8_UINT || info.format == VK_FORMAT_X8_D24_UNORM_PACK32;
        const bool isFloat = info.format == VK_FORMAT_D32_SFLOAT_S8_UINT || info.format == VK_FORMAT_D32_SFLOAT;
        if (FAILED(hr) || image == VK_NULL_HANDLE || (!is24 && !isFloat) || info.samples != VK_SAMPLE_COUNT_1_BIT ||
            info.extent.width != width || info.extent.height != height || !(info.usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT))
            continue;
        if (!g_gpu.hwDepth.buffer && !RtCreateBufferX64(g_sceneBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, false, g_gpu.hwDepth,
                "RT weapon mask depth buffer"))
            return;
        if (i >= 0 && !g_exactMaskBad) {
            static int s_fallbackLogs = 0;
            static ULONGLONG s_lastFallbackMs = 0;
            const ULONGLONG nowMs = GetTickCount64();
            if (s_fallbackLogs < 40 && nowMs - s_lastFallbackMs > 1000) {
                s_lastFallbackMs = nowMs;
                ++s_fallbackLogs;
                char why[200], line[260];
                RtDescribeWeaponDepthX64(why, sizeof(why));
                sprintf_s(line, "weapon mask fell back to the threshold: %s.", why);
                LogAo(line);
            }
        }
        ctx.hwDepthImage = image;
        ctx.hwDepthLayout = layout;
        ctx.hwDepthAspects = VK_IMAGE_ASPECT_DEPTH_BIT |
            ((info.format == VK_FORMAT_D24_UNORM_S8_UINT || info.format == VK_FORMAT_D32_SFLOAT_S8_UINT) ? VK_IMAGE_ASPECT_STENCIL_BIT : 0);
        ctx.pcComp.gi[2] = static_cast<uint32_t>(g_gpu.hwDepth.address);
        ctx.pcComp.gi[3] = static_cast<uint32_t>(g_gpu.hwDepth.address >> 32);
        FrameConstsGpu* fcp = static_cast<FrameConstsGpu*>(g_gpu.fc.mapped);
        fcp->mask[0] = p[10];
        fcp->mask[1] = p[14];
        fcp->mask[2] = is24 ? 1.0f : 0.0f;
        fcp->mask[3] = i < 0 ? 1.0f : 0.0f;
        static int s_loggedMode = -1;
        const int mode = i < 0 ? 1 : 0;
        if (s_loggedMode != mode) {
            s_loggedMode = mode;
            char b[200];
            sprintf_s(b, "Weapon mask on (%s): depth %ux%u VkFormat %d, proj[10]=%.6f proj[14]=%.4f.", mode ? "weapon-only copy" : "threshold", width, height,
                static_cast<int>(info.format), p[10], p[14]);
            LogAo(b);
        }
        return;
    }
    static bool s_missLogged = false;
    if (!s_missLogged) { s_missLogged = true; LogAo("Weapon mask unavailable: no scene-sized depth surface was bound this frame."); }
}

// Fills ctx for the scene composite when it applies: the key is on, not in a menu, and the frame's scene target is a
// single-sample 8-bit image that fits the buffer (allocated once, at the first size seen).
bool PrepareSceneComposite(RecordCtx& ctx)
{
    if (!g_modConfig.rayTracingCompositeMidFrame || !ctx.giImage || IsMenuActiveX64_Exported()) return false;
    const bool aoComp = g_modConfig.rayTracingAOComposite && g_modConfig.rayTracingAOStrength > 0;
    if (g_modConfig.rayTracingGIStrength <= 0 && !aoComp) return false;
    void* surf = GetFrameSceneColorSurfaceX64();
    if (!surf) return false;
    ID3D9VkInteropTextureX64* interop = nullptr;
    if (!QueryInteropGuarded(surf, &interop)) return false;
    VkImage image = VK_NULL_HANDLE;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImageCreateInfo info = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    const HRESULT hr = interop->GetVulkanImageInfo(&image, &layout, &info);
    interop->Release();
    const VkImageUsageFlags need = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (FAILED(hr) || image == VK_NULL_HANDLE || info.format != VK_FORMAT_B8G8R8A8_UNORM || info.samples != VK_SAMPLE_COUNT_1_BIT ||
        (info.usage & need) != need || info.extent.width < 64 || info.extent.height < 64 || info.extent.width > 8192 ||
        info.extent.height > 8192)
        return false;
    const VkDeviceSize bytes = static_cast<VkDeviceSize>(info.extent.width) * info.extent.height * 4;
    if (!g_gpu.scene.buffer) {
        if (!RtCreateBufferX64(bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
                VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, false, g_gpu.scene, "RT scene composite buffer"))
            return false;
        g_sceneBytes = bytes;
        char b[160];
        sprintf_s(b, "Composite now runs on the scene image at the main view's AO step (%ux%u, %.0f MB buffer), before the weapon.",
            info.extent.width, info.extent.height, bytes / 1048576.0);
        LogAo(b);
    }
    if (bytes > g_sceneBytes) return false;
    ctx.sceneImage = image;
    ctx.sceneLayout = layout;
    ctx.pcComp = ctx.pc;
    ctx.pcComp.dims[0] = info.extent.width;
    ctx.pcComp.dims[1] = info.extent.height;
    ctx.pcComp.dims[2] = 7;
    ctx.pcComp.params[0] = ctx.pc.dims[0]; // the GI image's size = the trace size
    ctx.pcComp.params[1] = ctx.pc.dims[1];
    ctx.pcComp.params[2] = static_cast<uint32_t>(g_modConfig.rayTracingGIStrength);
    ctx.pcComp.params[3] = aoComp ? static_cast<uint32_t>(g_modConfig.rayTracingAOStrength) : 0u;
    ctx.pcComp.gi[0] = static_cast<uint32_t>(g_gpu.scene.address);
    ctx.pcComp.gi[1] = static_cast<uint32_t>(g_gpu.scene.address >> 32);
    ctx.pcComp.gi[2] = 0;
    ctx.pcComp.gi[3] = 0;
    PrepareWeaponMask(ctx, info.extent.width, info.extent.height);
    return true;
}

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
    // Reduced-resolution trace (RayTracingQuality / RayTracingResolution): only when the composite pass applies the result,
    // because then the filtered image lives in our own GI texture (any size) and the engine's AO image stays empty. The
    // composite enlarges it with the depth-aware upsample. Without the composite the trace has to cover the engine's image.
    const bool aoCompositeWanted = g_modConfig.rayTracingAOComposite && g_modConfig.rayTracingAOStrength > 0;
    int traceW = width, traceH = height;
    if (aoCompositeWanted && scaling.resolutionPercent > 0 && scaling.resolutionPercent < 100) {
        traceW = (std::max)(64, width * scaling.resolutionPercent / 100);
        traceH = (std::max)(64, height * scaling.resolutionPercent / 100);
    }
    static int s_lastTraceW = 0, s_lastTraceH = 0;
    if (traceW != s_lastTraceW || traceH != s_lastTraceH) { g_prevValid = false; s_lastTraceW = traceW; s_lastTraceH = traceH; } // history is indexed by the trace size
    RecordCtx ctx = {};
    ctx.image = image;
    ctx.layout = layout;

    // Depth image for the "is a moving object in front" test.
    bool haveDepth = false;
    {
        VkImage dimg = VK_NULL_HANDLE;
        VkImageLayout dlay = VK_IMAGE_LAYOUT_UNDEFINED;
        uint32_t dw = 0, dh = 0;
        if (GetEngineDepthImage(&dimg, &dlay, &dw, &dh) && EnsureDepthBuffer(static_cast<int>(dw), static_cast<int>(dh))) {
            ctx.depthImage = dimg;
            ctx.depthLayout = dlay;
            ctx.depthW = dw;
            ctx.depthH = dh;
            haveDepth = true;
        }
    }
    const bool temporal = g_modConfig.rayTracingDenoiser;
    if (g_prevTlas != tlas) { g_prevValid = false; g_prevTlas = tlas; g_depthScale = 0.0f; }

    FrameConstsGpu* fcp = static_cast<FrameConstsGpu*>(g_gpu.fc.mapped);
    memset(fcp, 0, sizeof(*fcp));
    if (g_prevValid) {
        memcpy(fcp->prevOrigin, g_prevCam.origin, sizeof(float) * 3);
        memcpy(fcp->prevRight, g_prevCam.right, sizeof(float) * 3);
        fcp->prevRight[3] = g_prevCam.tanX;
        memcpy(fcp->prevUp, g_prevCam.up, sizeof(float) * 3);
        fcp->prevUp[3] = g_prevCam.tanY;
        memcpy(fcp->prevFwd, g_prevCam.fwd, sizeof(float) * 3);
    }
    {
        uint32_t flags = 0;
        if (haveDepth) {
            flags |= kFlagDepth;
            if (g_depthScale > 0.0f) flags |= kFlagScale;
        }
        if (temporal && g_prevValid) flags |= kFlagHistory;
        if (g_modConfig.rayTracingShowSkippedPixels) flags |= kFlagShowSkipped;
        fcp->hdr[0] = flags;
        fcp->hdr[1] = static_cast<uint32_t>(g_gpu.depthW) | (static_cast<uint32_t>(g_gpu.depthH) << 16);
        const float scale = g_depthScale > 0.0f ? g_depthScale : 1.0f;
        const float blend = 0.12f; // weight of this frame's value once a history exists
        if (temporal) {
            // Anti-aliasing: each frame's rays go through a different point inside the pixel (Halton 2,3 over 8
            // frames) and the history averages them.
            auto halton = [](uint32_t i, uint32_t base) { float f = 1.0f, r = 0.0f; while (i) { f /= base; r += f * (i % base); i /= base; } return r; };
            static uint32_t s_frame = 0;
            const uint32_t k = (s_frame++ % 8u) + 1u;
            fcp->jitter[0] = halton(k, 2) - 0.5f;
            fcp->jitter[1] = halton(k, 3) - 0.5f;
        }
        memcpy(&fcp->hdr[2], &scale, 4);
        memcpy(&fcp->hdr[3], &blend, 4);
        const VkDeviceAddress wr = g_gpu.hist[g_histCur].address, rd = g_gpu.hist[g_histCur ^ 1].address;
        fcp->hist[0] = static_cast<uint32_t>(wr);
        fcp->hist[1] = static_cast<uint32_t>(wr >> 32);
        fcp->hist[2] = static_cast<uint32_t>(rd);
        fcp->hist[3] = static_cast<uint32_t>(rd >> 32);
        const VkDeviceAddress da = g_gpu.depth.address;
        fcp->dptr[0] = static_cast<uint32_t>(da);
        fcp->dptr[1] = static_cast<uint32_t>(da >> 32);
        ctx.pc.fc[0] = static_cast<uint32_t>(g_gpu.fc.address);
        ctx.pc.fc[1] = static_cast<uint32_t>(g_gpu.fc.address >> 32);
    }
    ctx.readBack = g_tickCount < 6 || (g_tickCount % 1800) == 0;
    // GPU timestamps on the frames that get logged (and a few in between so a spike shows up).
    if (!g_gpu.timing && rt.createQueryPool && rt.timestampPeriodNs > 0.0f) {
        VkQueryPoolCreateInfo qi = { VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO };
        qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qi.queryCount = 4;
        if (rt.createQueryPool(rt.device, &qi, nullptr, &g_gpu.timing) != VK_SUCCESS) g_gpu.timing = VK_NULL_HANDLE;
    }
    { const long long logged = g_tickCount + 1; // the log below runs after the counter is incremented
      ctx.timed = g_gpu.timing != VK_NULL_HANDLE && (logged <= 3 || logged == 60 || logged == 240 || (logged % 1800) == 0); }
    memcpy(ctx.pc.origin, cam.origin, sizeof(float) * 3);
    ctx.pc.origin[3] = static_cast<float>(scaling.maxDistance);
    memcpy(ctx.pc.right, cam.right, sizeof(float) * 3);
    ctx.pc.right[3] = cam.tanX;
    memcpy(ctx.pc.up, cam.up, sizeof(float) * 3);
    ctx.pc.up[3] = cam.tanY;
    memcpy(ctx.pc.fwd, cam.fwd, sizeof(float) * 3);
    ctx.pc.fwd[3] = static_cast<float>(g_modConfig.rayTracingAORadius); // game units
    ctx.pc.dims[0] = static_cast<uint32_t>(traceW);
    ctx.pc.dims[1] = static_cast<uint32_t>(traceH);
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
    bool giOn = false;
    const bool aoComposite = g_modConfig.rayTracingAOComposite && g_modConfig.rayTracingAOStrength > 0;
    if ((aoComposite || (g_modConfig.rayTracingGIStrength > 0 && (ctx.pc.gi[0] || ctx.pc.gi[1]))) &&
        EnsureGiBuffer(width, height)) {
        VkImage gimg = VK_NULL_HANDLE;
        VkImageLayout glay = VK_IMAGE_LAYOUT_UNDEFINED;
        if (EnsureGiTexture(device, traceW, traceH, &gimg, &glay)) {
            ctx.giImage = gimg;
            ctx.giLayout = glay;
            fcp->giLo = static_cast<uint32_t>(g_gpu.gi.address);
            fcp->giHi = static_cast<uint32_t>(g_gpu.gi.address >> 32);
            giOn = true;
        }
    }
    // RT sun shadows: one more output of the same trace (the sun direction comes from the engine's fog constants,
    // see rt_sunshadow_x64.cpp). The texture is the trace size; the patched sun-shadow shaders read it by screen UV.
    bool sunOn = false;
    if (g_modConfig.rayTracedSunShadows && g_sunDirKnown && EnsureSunBuffer(width, height)) {
        VkImage simg = VK_NULL_HANDLE;
        VkImageLayout slay = VK_IMAGE_LAYOUT_UNDEFINED;
        if (EnsureSunTexture(device, traceW, traceH, &simg, &slay)) {
            ctx.sunImage = simg;
            ctx.sunLayout = slay;
            memcpy(fcp->sunDir, g_sunDir, sizeof(float) * 3);
            fcp->sunAddr[0] = static_cast<uint32_t>(g_gpu.sun.address);
            fcp->sunAddr[1] = static_cast<uint32_t>(g_gpu.sun.address >> 32);
            sunOn = true;
        }
    }
    // With the composite pass applying the occlusion, the engine's SSAO image stays empty (no double darkening).
    if (giOn && aoComposite) ctx.pc.params[3] &= 0xFFu;
    if (traceW != width || traceH != height) {
        if (giOn && aoComposite) {
            ctx.skipEngineCopy = true;
            ctx.readBack = false;
        } else { // the composite is not going to run: trace at full size so the engine's image is fully covered
            ctx.pc.dims[0] = static_cast<uint32_t>(width);
            ctx.pc.dims[1] = static_cast<uint32_t>(height);
        }
    }

    if (sunOn) {
        // Second dispatch with the same camera, sun visibility only (mode 6). The patched sun-shadow shaders reproject each
        // fragment into THIS camera's screen (see rt_sunshadow_x64.cpp), so the camera only has to be remembered, not predicted.
        ctx.sunPass = true;
        ctx.pcSun = ctx.pc;
        ctx.pcSun.dims[2] = 6;
    }
    const bool composited = PrepareSceneComposite(ctx);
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

    if (composited) RtGiMarkCompositedX64(); // the end-of-frame composite must not apply it a second time
    if (giOn) {
        g_giStampMs = GetTickCount64();
    }
    if (sunOn) { g_sunStampMs = GetTickCount64(); g_sunMainW = width; g_sunMainH = height; g_sunTraceCam = cam; g_sunTraceCamValid = true; }
    if (g_sunTexW > 0) { g_sunMainW = width; g_sunMainH = height; }

    // This frame's statistics -> next frame's depth calibration; this frame's camera and history -> next frame.
    {
        const FrameConstsGpu* fr = fcp;
        uint32_t total = 0, peak = 0;
        int peakBin = 0;
        for (int b = 0; b < 256; ++b) total += fr->ratio[b];
        for (int b = 1; b < 255; ++b) {
            const uint32_t sum3 = fr->ratio[b - 1] + fr->ratio[b] + fr->ratio[b + 1];
            if (sum3 > peak) { peak = sum3; peakBin = b; }
        }
        g_calibConfidence = total ? static_cast<float>(peak) / static_cast<float>(total) : 0.0f;
        if (haveDepth && total >= 300 && g_calibConfidence >= 0.35f) {
            // Weighted centre of the three peak bins, in octaves.
            const double w0 = fr->ratio[peakBin - 1], w1 = fr->ratio[peakBin], w2 = fr->ratio[peakBin + 1];
            const double centre = ((peakBin - 1) * w0 + peakBin * w1 + (peakBin + 1) * w2) / (w0 + w1 + w2);
            g_depthScale = static_cast<float>(exp2((centre + 0.5 - 128.0) / 16.0));
        } else if (!haveDepth || g_calibConfidence < 0.2f) {
            g_depthScale = 0.0f; // not trustworthy: no foreign-object test until it is
        }
        g_foreignFraction = fr->testedCount ? static_cast<float>(fr->foreignCount) / static_cast<float>(fr->testedCount) : 0.0f;
        g_prevCam = cam;
        g_prevValid = true;
        g_histCur ^= 1;
        g_histFrames = temporal ? g_histFrames + 1 : 0;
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
    if (g_tickCount <= 3 || g_tickCount == 60 || g_tickCount == 240 || (g_tickCount % 1800) == 0) {
        const double ms = static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0 / static_cast<double>(f.QuadPart);
        char buf[300];
        sprintf_s(buf, "frame %lld: trace %ux%u (engine image %dx%d, %d%% preset), %d ray(s)/pixel, %s, trace+filter+copy+wait %.2f ms.", g_tickCount,
            ctx.pc.dims[0], ctx.pc.dims[1], width, height, scaling.resolutionPercent, scaling.raysPerPixel,
            g_modConfig.rayTracingDenoiser ? "filtered" : "unfiltered", ms);
        LogAo(buf);
        if (ctx.timed) {
            uint64_t ts[4] = {};
            if (rt.getQueryPoolResults(rt.device, g_gpu.timing, 0, 4, sizeof(ts), ts, sizeof(uint64_t),
                    VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
                const double ns = static_cast<double>(rt.timestampPeriodNs);
                sprintf_s(buf, "GPU time of the RT passes: trace %.3f ms, filter %.3f ms, copy+barriers %.3f ms, total %.3f ms "
                    "(the wait above also covers the game's earlier GPU work in the same queue).",
                    (ts[1] - ts[0]) * ns * 1e-6, (ts[2] - ts[1]) * ns * 1e-6, (ts[3] - ts[2]) * ns * 1e-6,
                    (ts[3] - ts[0]) * ns * 1e-6);
                LogAo(buf);
            }
        }
        if (ctx.hwDepthImage) {
            const double share = 100.0 * fcp->maskCount[0] / (((ctx.pcComp.dims[0] + 7) / 8) * ((ctx.pcComp.dims[1] + 7) / 8));
            sprintf_s(buf, "weapon mask: %.1f%% of sampled pixels left out of the composite.", share);
            LogAo(buf);
            if (fcp->mask[3] > 0.5f && share > 60.0) {
                g_exactMaskBad = true;
                LogAo("The weapon-only depth copy covered most of the screen (not weapon-only); using the threshold mask instead.");
            }
        }
        sprintf_s(buf, "depth test: %s, engine/traced depth scale %.4f (peak share %.2f), %.1f%% of sampled pixels "
            "belong to moving objects; temporal history %lld frame(s).", haveDepth ? "depth image ok" : "NO depth image",
            static_cast<double>(g_depthScale), static_cast<double>(g_calibConfidence),
            static_cast<double>(g_foreignFraction) * 100.0, g_histFrames);
        LogAo(buf);
    }
}

void __fastcall Hook_SsaoCalcBlur(void* view)
{
    g_origSsaoCalcBlur(view);
    if (g_modConfig.modernizeSandstormFx || g_pluginSceneAccess) {
        RtCameraX64 c = {};
        if (RtGetEngineCameraX64(c)) { g_dustSceneCam = c; g_dustSceneCamStampMs = GetTickCount64(); }
    }
    RunRtAo();
}

} // namespace

// The main scene camera captured during this frame's SSAO pass, for the dust pass. False if stale (>250 ms).
extern "C" bool GetDustSceneCameraX64(RtCameraX64* out)
{
    if (!out || GetTickCount64() - g_dustSceneCamStampMs > 250) return false;
    *out = g_dustSceneCam;
    return true;
}

extern "C" bool PluginSceneAccessWantedX64() { return g_pluginSceneAccess; }

// A plugin asked for scene passes, the camera and the depth image (core_plugin_api_x64.cpp).
extern "C" void RequestPluginSceneAccessX64()
{
    g_pluginSceneAccess = true;
    InstallRtAoHookX64();
    InstallSceneTriggerHookX64();
}

// The engine's linear depth target as a texture (AddRef'd, caller Releases), or null if it is not fresh.
extern "C" void* AcquireEngineFloatZTextureX64()
{
    void* surf = GetEngineFloatZSurfaceX64();
    if (!surf) return nullptr;
    IDirect3DTexture9* tex = nullptr;
    __try {
        if (FAILED(static_cast<IDirect3DSurface9*>(surf)->GetContainer(__uuidof(IDirect3DTexture9), reinterpret_cast<void**>(&tex)))) return nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
    // 2026-12-10: one-time size log, for the dust pass depth-line artifact (the shader samples this by screen UV).
    static bool s_sizeLogged = false;
    if (tex && !s_sizeLogged) {
        s_sizeLogged = true;
        D3DSURFACE_DESC d = {};
        if (SUCCEEDED(tex->GetLevelDesc(0, &d))) {
            char b[160];
            sprintf_s(b, "[dust] engine float-Z texture is %ux%u (format %u, pool %u).", d.Width, d.Height,
                      static_cast<unsigned>(d.Format), static_cast<unsigned>(d.Pool));
            LogFromController(b);
        }
    }
    return tex;
}

// The coloured GI texture for the composite pass, or null when GI is off or this frame's result is stale.
extern "C" void* RtGetGiTextureX64()
{
    if (!g_giTex || g_giStampMs == 0 || GetTickCount64() - g_giStampMs > 500) return nullptr;
    return g_giTex;
}

// The coloured GI texture's size in pixels (0 when there is none), for the composite pass's depth-aware upsample.
extern "C" void RtGetGiTextureSizeX64(int* w, int* h)
{
    if (w) *w = g_giTex ? g_giTexW : 0;
    if (h) *h = g_giTex ? g_giTexH : 0;
}

extern "C" void InstallRtAoHookX64()
{
    if (!(g_modConfig.rayTracingEnabled && g_modConfig.rayTracedAO) && !g_modConfig.modernizeSandstormFx &&
        !g_pluginSceneAccess) return;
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


// ---- RT sun shadows: the interface rt_sunshadow_x64.cpp uses ------------------------------------------
// The sun direction (unit vector toward the sun), captured from the engine's own fog constants.
extern "C" void RtSetSunDirectionX64(float x, float y, float z)
{
    g_sunDir[0] = x; g_sunDir[1] = y; g_sunDir[2] = z;
    g_sunDirKnown = true;
}

// The visibility texture to bind at the sun shadow sampler, or null when none is fresh (no trace in the last half
// second). mainW/mainH = the engine image size the trace was made for; any view with another aspect is not the main view.
extern "C" void* RtGetSunVisibilityTextureX64(int* mainW, int* mainH)
{
    // Availability goes false after a device recreation, when this texture still belongs to the old device.
    if (!IsRayTracingAvailableX64() || !g_sunTex || g_sunStampMs == 0 || GetTickCount64() - g_sunStampMs > 500) return nullptr;
    if (mainW) *mainW = g_sunMainW;
    if (mainH) *mainH = g_sunMainH;
    return g_sunTex;
}

// The camera the sun visibility texture was traced from (the patched shaders reproject into it).
extern "C" bool RtGetSunTraceCameraX64(RtCameraX64* out)
{
    if (!out || !g_sunTraceCamValid) return false;
    *out = g_sunTraceCam;
    return true;
}
