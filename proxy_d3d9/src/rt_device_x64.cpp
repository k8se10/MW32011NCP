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
