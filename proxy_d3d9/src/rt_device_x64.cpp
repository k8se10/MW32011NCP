// Ray-traced lighting, step 1: device capability probe. See rt_device_x64.h.
#include "rt_device_x64.h"

#include <windows.h>
#include <cstdio>
#include <cstring>

#include "mod_config.h"

extern void LogFromController(const char* msg);        // dllmain.cpp
extern VkInstance GetDxvkVkInstanceX64();              // streamline_integration_x64.cpp
extern VkDevice GetDxvkVkDeviceX64();                  // streamline_integration_x64.cpp
extern VkPhysicalDevice GetDxvkVkPhysicalDeviceX64();  // streamline_integration_x64.cpp

namespace {

RtVulkanX64 g_rt;
bool g_rtAvailable = false;
VkDevice g_rtProbedDevice = VK_NULL_HANDLE;

template <typename T>
bool LoadDeviceFn(T& out, const char* name)
{
    out = reinterpret_cast<T>(g_rt.getDeviceProcAddr(g_rt.device, name));
    return out != nullptr;
}

void LogRt(const char* msg)
{
    char buf[600];
    sprintf_s(buf, "[rt] %s", msg);
    LogFromController(buf);
}

} // namespace

extern "C" void InitRayTracingForDeviceX64()
{
    if (!g_modConfig.rayTracingEnabled) return;
    if (g_modConfig.graphicsApi != GraphicsApi::Vulkan) {
        LogRt("RayTracing=1 needs GraphicsApi=Vulkan; ray tracing is off this session.");
        return;
    }

    VkInstance instance = GetDxvkVkInstanceX64();
    VkDevice device = GetDxvkVkDeviceX64();
    VkPhysicalDevice phys = GetDxvkVkPhysicalDeviceX64();
    if (!instance || !device || !phys) {
        LogRt("DXVK's Vulkan handles are not available; ray tracing is off this session.");
        return;
    }
    if (device == g_rtProbedDevice) return; // already probed this device
    g_rtProbedDevice = device;
    g_rtAvailable = false;
    g_rt = RtVulkanX64{};
    g_rt.instance = instance;
    g_rt.device = device;
    g_rt.physicalDevice = phys;

    HMODULE vulkanModule = GetModuleHandleA("vulkan-1.dll");
    if (!vulkanModule) vulkanModule = GetModuleHandleA("winevulkan.dll");
    auto getInstanceProcAddr = vulkanModule
        ? reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(vulkanModule, "vkGetInstanceProcAddr"))
        : nullptr;
    if (!getInstanceProcAddr) {
        LogRt("Vulkan loader not found in the process; ray tracing is off this session.");
        return;
    }
    g_rt.getDeviceProcAddr = reinterpret_cast<PFN_vkGetDeviceProcAddr>(
        getInstanceProcAddr(instance, "vkGetDeviceProcAddr"));
    auto getProps2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(
        getInstanceProcAddr(instance, "vkGetPhysicalDeviceProperties2"));
    if (!g_rt.getDeviceProcAddr || !getProps2) {
        LogRt("vkGetDeviceProcAddr / vkGetPhysicalDeviceProperties2 unavailable; ray tracing is off.");
        return;
    }

    VkPhysicalDeviceAccelerationStructurePropertiesKHR asProps = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR };
    VkPhysicalDeviceProperties2 props = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2 };
    props.pNext = &asProps;
    getProps2(phys, &props);
    strncpy_s(g_rt.deviceName, props.properties.deviceName, _TRUNCATE);

    // Functions of an extension the device was not created with resolve to
    // NULL, so this is the real test that DXVK enabled them.
    bool ok = true;
    ok &= LoadDeviceFn(g_rt.createAccelerationStructure, "vkCreateAccelerationStructureKHR");
    ok &= LoadDeviceFn(g_rt.destroyAccelerationStructure, "vkDestroyAccelerationStructureKHR");
    ok &= LoadDeviceFn(g_rt.getAccelerationStructureBuildSizes, "vkGetAccelerationStructureBuildSizesKHR");
    ok &= LoadDeviceFn(g_rt.cmdBuildAccelerationStructures, "vkCmdBuildAccelerationStructuresKHR");
    ok &= LoadDeviceFn(g_rt.getAccelerationStructureDeviceAddress, "vkGetAccelerationStructureDeviceAddressKHR");
    ok &= LoadDeviceFn(g_rt.getBufferDeviceAddress, "vkGetBufferDeviceAddress");

    bool coreOk = true;
    coreOk &= LoadDeviceFn(g_rt.createBuffer, "vkCreateBuffer");
    coreOk &= LoadDeviceFn(g_rt.destroyBuffer, "vkDestroyBuffer");
    coreOk &= LoadDeviceFn(g_rt.getBufferMemoryRequirements, "vkGetBufferMemoryRequirements");
    coreOk &= LoadDeviceFn(g_rt.allocateMemory, "vkAllocateMemory");
    coreOk &= LoadDeviceFn(g_rt.freeMemory, "vkFreeMemory");
    coreOk &= LoadDeviceFn(g_rt.bindBufferMemory, "vkBindBufferMemory");
    coreOk &= LoadDeviceFn(g_rt.mapMemory, "vkMapMemory");
    coreOk &= LoadDeviceFn(g_rt.createCommandPool, "vkCreateCommandPool");
    coreOk &= LoadDeviceFn(g_rt.allocateCommandBuffers, "vkAllocateCommandBuffers");
    coreOk &= LoadDeviceFn(g_rt.beginCommandBuffer, "vkBeginCommandBuffer");
    coreOk &= LoadDeviceFn(g_rt.endCommandBuffer, "vkEndCommandBuffer");
    coreOk &= LoadDeviceFn(g_rt.resetCommandBuffer, "vkResetCommandBuffer");
    coreOk &= LoadDeviceFn(g_rt.queueSubmit, "vkQueueSubmit");
    coreOk &= LoadDeviceFn(g_rt.createFence, "vkCreateFence");
    coreOk &= LoadDeviceFn(g_rt.waitForFences, "vkWaitForFences");
    coreOk &= LoadDeviceFn(g_rt.resetFences, "vkResetFences");
    coreOk &= LoadDeviceFn(g_rt.cmdPipelineBarrier, "vkCmdPipelineBarrier");
    coreOk &= LoadDeviceFn(g_rt.createShaderModule, "vkCreateShaderModule");
    coreOk &= LoadDeviceFn(g_rt.destroyShaderModule, "vkDestroyShaderModule");
    coreOk &= LoadDeviceFn(g_rt.createDescriptorSetLayout, "vkCreateDescriptorSetLayout");
    coreOk &= LoadDeviceFn(g_rt.destroyDescriptorSetLayout, "vkDestroyDescriptorSetLayout");
    coreOk &= LoadDeviceFn(g_rt.createPipelineLayout, "vkCreatePipelineLayout");
    coreOk &= LoadDeviceFn(g_rt.destroyPipelineLayout, "vkDestroyPipelineLayout");
    coreOk &= LoadDeviceFn(g_rt.createComputePipelines, "vkCreateComputePipelines");
    coreOk &= LoadDeviceFn(g_rt.destroyPipeline, "vkDestroyPipeline");
    coreOk &= LoadDeviceFn(g_rt.createDescriptorPool, "vkCreateDescriptorPool");
    coreOk &= LoadDeviceFn(g_rt.destroyDescriptorPool, "vkDestroyDescriptorPool");
    coreOk &= LoadDeviceFn(g_rt.allocateDescriptorSets, "vkAllocateDescriptorSets");
    coreOk &= LoadDeviceFn(g_rt.updateDescriptorSets, "vkUpdateDescriptorSets");
    coreOk &= LoadDeviceFn(g_rt.cmdBindPipeline, "vkCmdBindPipeline");
    coreOk &= LoadDeviceFn(g_rt.cmdBindDescriptorSets, "vkCmdBindDescriptorSets");
    coreOk &= LoadDeviceFn(g_rt.cmdDispatch, "vkCmdDispatch");
    coreOk &= LoadDeviceFn(g_rt.cmdPushConstants, "vkCmdPushConstants");
    coreOk &= LoadDeviceFn(g_rt.cmdCopyBufferToImage, "vkCmdCopyBufferToImage");
    coreOk &= LoadDeviceFn(g_rt.cmdCopyImageToBuffer, "vkCmdCopyImageToBuffer");
    {
        bool timing = true;
        timing &= LoadDeviceFn(g_rt.createQueryPool, "vkCreateQueryPool");
        timing &= LoadDeviceFn(g_rt.destroyQueryPool, "vkDestroyQueryPool");
        timing &= LoadDeviceFn(g_rt.cmdResetQueryPool, "vkCmdResetQueryPool");
        timing &= LoadDeviceFn(g_rt.cmdWriteTimestamp, "vkCmdWriteTimestamp");
        timing &= LoadDeviceFn(g_rt.getQueryPoolResults, "vkGetQueryPoolResults");
        g_rt.timestampPeriodNs = timing ? props.properties.limits.timestampPeriod : 0.0f;
    }
    auto getMemProps = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(
        getInstanceProcAddr(instance, "vkGetPhysicalDeviceMemoryProperties"));
    if (getMemProps) getMemProps(phys, &g_rt.memoryProperties);
    if (!coreOk || !getMemProps) {
        LogRt("A core Vulkan function could not be resolved; ray tracing is off this session.");
        return;
    }

    char buf[500];
    if (!ok) {
        sprintf_s(buf, "Ray queries are NOT enabled on DXVK's device (GPU '%s'). Either the GPU or "
            "driver lacks VK_KHR_ray_query / VK_KHR_acceleration_structure, or the loaded DXVK is "
            "not an MW32011DXVK build with dxvk.enableRayQueryInterop. Ray tracing is off this "
            "session (see iw5sp_d3d9.log for DXVK's enabled extensions).", g_rt.deviceName);
        LogRt(buf);
        return;
    }

    g_rt.minScratchOffsetAlignment = asProps.minAccelerationStructureScratchOffsetAlignment;
    g_rt.maxPrimitiveCount = asProps.maxPrimitiveCount;
    g_rt.maxInstanceCount = asProps.maxInstanceCount;
    g_rtAvailable = true;

    RtScalingX64 s = GetRtScalingX64();
    sprintf_s(buf, "Ray queries enabled on DXVK's device (GPU '%s'; max %llu primitives, %llu "
        "instances, scratch alignment %u). Quality %d -> %d%% resolution, %d ray(s)/pixel, max "
        "distance %d.", g_rt.deviceName,
        static_cast<unsigned long long>(g_rt.maxPrimitiveCount),
        static_cast<unsigned long long>(g_rt.maxInstanceCount),
        g_rt.minScratchOffsetAlignment, g_modConfig.rayTracingQuality,
        s.resolutionPercent, s.raysPerPixel, s.maxDistance);
    LogRt(buf);
}

extern "C" void DisableRayTracingAfterDeviceRecreateX64()
{
    g_rtAvailable = false;
}

bool IsRayTracingAvailableX64()
{
    return g_rtAvailable;
}

const RtVulkanX64& GetRtVulkanX64()
{
    return g_rt;
}

RtScalingX64 GetRtScalingX64()
{
    // Presets: Low, Medium, High, Ultra. 4 = Custom (the three config values).
    static const RtScalingX64 kPresets[4] = {
        { 33, 1, 1000 },
        { 50, 1, 1500 },
        { 75, 1, 2500 },
        { 100, 2, 4000 },
    };
    int q = g_modConfig.rayTracingQuality;
    if (q >= 0 && q < 4) return kPresets[q];
    return { g_modConfig.rayTracingResolution, g_modConfig.rayTracingRaysPerPixel,
             g_modConfig.rayTracingMaxDistance };
}

// ---- Buffers and one-shot submissions (step 2) -----------------------------

#include "dxvk_interop_x64.h"

extern VkQueue GetDxvkVkQueueX64();                    // streamline_integration_x64.cpp
extern uint32_t GetDxvkVkGraphicsQueueFamilyIndexX64(); // streamline_integration_x64.cpp

namespace {

VkCommandPool g_rtPool = VK_NULL_HANDLE;
VkCommandBuffer g_rtCmd = VK_NULL_HANDLE;
VkFence g_rtFence = VK_NULL_HANDLE;
VkDevice g_rtCmdDevice = VK_NULL_HANDLE;
bool g_rtFenceBusy = false; // a timed-out submission may still own the command buffer

bool FindMemoryType(uint32_t typeBits, VkMemoryPropertyFlags want, uint32_t& outIndex)
{
    const VkPhysicalDeviceMemoryProperties& mp = g_rt.memoryProperties;
    for (uint32_t i = 0; i < mp.memoryTypeCount; ++i) {
        if ((typeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) {
            outIndex = i;
            return true;
        }
    }
    return false;
}

bool EnsureSubmitResources()
{
    if (g_rtCmdDevice == g_rt.device && g_rtCmd != VK_NULL_HANDLE) return true;
    // A new device: the old pool/fence belonged to a destroyed device, drop them.
    g_rtPool = VK_NULL_HANDLE;
    g_rtCmd = VK_NULL_HANDLE;
    g_rtFence = VK_NULL_HANDLE;
    g_rtFenceBusy = false;
    g_rtCmdDevice = g_rt.device;

    VkCommandPoolCreateInfo pi = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
    pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pi.queueFamilyIndex = GetDxvkVkGraphicsQueueFamilyIndexX64();
    if (g_rt.createCommandPool(g_rt.device, &pi, nullptr, &g_rtPool) != VK_SUCCESS) {
        LogRt("vkCreateCommandPool failed.");
        return false;
    }
    VkCommandBufferAllocateInfo ai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
    ai.commandPool = g_rtPool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    if (g_rt.allocateCommandBuffers(g_rt.device, &ai, &g_rtCmd) != VK_SUCCESS) {
        LogRt("vkAllocateCommandBuffers failed.");
        g_rtCmd = VK_NULL_HANDLE;
        return false;
    }
    VkFenceCreateInfo fi = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    if (g_rt.createFence(g_rt.device, &fi, nullptr, &g_rtFence) != VK_SUCCESS) {
        LogRt("vkCreateFence failed.");
        g_rtCmd = VK_NULL_HANDLE;
        return false;
    }
    return true;
}

} // namespace

bool RtCreateBufferX64(VkDeviceSize size, VkBufferUsageFlags usage, bool hostVisible,
                       RtBufferX64& out, const char* what)
{
    out = RtBufferX64{};
    if (!g_rtAvailable || size == 0) return false;
    char buf[300];

    VkBufferCreateInfo bi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    bi.size = size;
    bi.usage = usage;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkResult vr = g_rt.createBuffer(g_rt.device, &bi, nullptr, &out.buffer);
    if (vr != VK_SUCCESS) {
        sprintf_s(buf, "vkCreateBuffer failed for %s (%llu bytes, VkResult=%d).", what,
            static_cast<unsigned long long>(size), static_cast<int>(vr));
        LogRt(buf);
        out = RtBufferX64{};
        return false;
    }

    VkMemoryRequirements req = {};
    g_rt.getBufferMemoryRequirements(g_rt.device, out.buffer, &req);
    uint32_t typeIndex = 0;
    VkMemoryPropertyFlags want = hostVisible
        ? (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)
        : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    if (!FindMemoryType(req.memoryTypeBits, want, typeIndex)) {
        sprintf_s(buf, "No suitable memory type for %s.", what);
        LogRt(buf);
        RtDestroyBufferX64(out);
        return false;
    }

    VkMemoryAllocateFlagsInfo flags = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO };
    flags.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
    VkMemoryAllocateInfo mi = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    mi.allocationSize = req.size;
    mi.memoryTypeIndex = typeIndex;
    if (usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) mi.pNext = &flags;
    vr = g_rt.allocateMemory(g_rt.device, &mi, nullptr, &out.memory);
    if (vr != VK_SUCCESS) {
        sprintf_s(buf, "vkAllocateMemory failed for %s (%llu bytes, VkResult=%d).", what,
            static_cast<unsigned long long>(req.size), static_cast<int>(vr));
        LogRt(buf);
        out.memory = VK_NULL_HANDLE;
        RtDestroyBufferX64(out);
        return false;
    }
    g_rt.bindBufferMemory(g_rt.device, out.buffer, out.memory, 0);
    if (hostVisible && g_rt.mapMemory(g_rt.device, out.memory, 0, VK_WHOLE_SIZE, 0, &out.mapped) != VK_SUCCESS) {
        sprintf_s(buf, "vkMapMemory failed for %s.", what);
        LogRt(buf);
        RtDestroyBufferX64(out);
        return false;
    }
    if (usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) {
        VkBufferDeviceAddressInfo ai = { VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO };
        ai.buffer = out.buffer;
        out.address = g_rt.getBufferDeviceAddress(g_rt.device, &ai);
    }
    out.size = size;
    return true;
}

void RtDestroyBufferX64(RtBufferX64& b)
{
    if (g_rtAvailable) {
        if (b.buffer) g_rt.destroyBuffer(g_rt.device, b.buffer, nullptr);
        if (b.memory) g_rt.freeMemory(g_rt.device, b.memory, nullptr); // unmaps implicitly
    }
    b = RtBufferX64{};
}

VkDevice RtQueryVkDeviceOfD3D9X64(void* d3d9Device)
{
    if (!d3d9Device) return VK_NULL_HANDLE;
    ID3D9VkInteropDeviceX64* interop = nullptr;
    if (FAILED(reinterpret_cast<IUnknown*>(d3d9Device)->QueryInterface(
            IID_ID3D9VkInteropDevice_X64, reinterpret_cast<void**>(&interop))) || !interop)
        return VK_NULL_HANDLE;
    VkInstance inst = VK_NULL_HANDLE;
    VkPhysicalDevice phys = VK_NULL_HANDLE;
    VkDevice dev = VK_NULL_HANDLE;
    interop->GetVulkanHandles(&inst, &phys, &dev);
    interop->Release();
    return dev;
}

RtSubmitResultX64 RtSubmitAndWaitX64(void* d3d9Device, RtRecordFnX64 record, void* ctx,
                                     const char* what, uint32_t timeoutMs)
{
    char buf[300];
    if (!g_rtAvailable || !d3d9Device || !record) return RtSubmitResultX64::Failed;
    VkQueue queue = GetDxvkVkQueueX64();
    if (!queue || !EnsureSubmitResources()) return RtSubmitResultX64::Failed;

    if (g_rtFenceBusy) {
        // An earlier submission timed out. Only reuse the command buffer once it finished.
        if (g_rt.waitForFences(g_rt.device, 1, &g_rtFence, VK_TRUE, 0) != VK_SUCCESS)
            return RtSubmitResultX64::Failed;
        g_rt.resetFences(g_rt.device, 1, &g_rtFence);
        g_rtFenceBusy = false;
    }

    ID3D9VkInteropDeviceX64* interop = nullptr;
    if (FAILED(reinterpret_cast<IUnknown*>(d3d9Device)->QueryInterface(
            IID_ID3D9VkInteropDevice_X64, reinterpret_cast<void**>(&interop))) || !interop) {
        sprintf_s(buf, "%s: DXVK interop device unavailable, nothing submitted.", what);
        LogRt(buf);
        return RtSubmitResultX64::Failed;
    }
    interop->FlushRenderingCommands();
    interop->LockSubmissionQueue(); // no D3D9 calls on this thread until released

    g_rt.resetCommandBuffer(g_rtCmd, 0);
    VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VkResult vr = g_rt.beginCommandBuffer(g_rtCmd, &bi);
    if (vr == VK_SUCCESS) {
        VkMemoryBarrier mb = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
        mb.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        g_rt.cmdPipelineBarrier(g_rtCmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
            VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
        record(g_rtCmd, ctx);
        g_rt.cmdPipelineBarrier(g_rtCmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
            VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
        vr = g_rt.endCommandBuffer(g_rtCmd);
    }
    if (vr == VK_SUCCESS) {
        VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
        si.commandBufferCount = 1;
        si.pCommandBuffers = &g_rtCmd;
        vr = g_rt.queueSubmit(queue, 1, &si, g_rtFence);
    }
    interop->ReleaseSubmissionQueue();
    interop->Release();

    if (vr != VK_SUCCESS) {
        sprintf_s(buf, "%s: recording/submission failed (VkResult=%d).", what, static_cast<int>(vr));
        LogRt(buf);
        return RtSubmitResultX64::Failed;
    }

    vr = g_rt.waitForFences(g_rt.device, 1, &g_rtFence, VK_TRUE,
        static_cast<uint64_t>(timeoutMs) * 1000000ULL);
    if (vr == VK_TIMEOUT) {
        g_rtFenceBusy = true;
        sprintf_s(buf, "%s: GPU did not finish within %u ms. Its resources are kept alive.", what, timeoutMs);
        LogRt(buf);
        return RtSubmitResultX64::TimedOut;
    }
    if (vr != VK_SUCCESS) {
        g_rtFenceBusy = true;
        sprintf_s(buf, "%s: vkWaitForFences failed (VkResult=%d).", what, static_cast<int>(vr));
        LogRt(buf);
        return RtSubmitResultX64::TimedOut;
    }
    g_rt.resetFences(g_rt.device, 1, &g_rtFence);
    return RtSubmitResultX64::Ok;
}
