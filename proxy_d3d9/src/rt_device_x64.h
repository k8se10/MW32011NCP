#pragma once
// Ray-traced lighting, step 1 (2026-12-08): device capability probe and the
// shared Vulkan entry points every later RT module uses (scene / BLAS+TLAS,
// passes, bake). x64 only, [Video] GraphicsApi=Vulkan only, Campaign/Survival.
//
// MW32011NCP asks MW32011DXVK (fork option dxvk.enableRayQueryInterop, set
// through DXVK_CONFIG in dllmain.cpp) to enable VK_KHR_acceleration_structure,
// VK_KHR_ray_query and VK_KHR_deferred_host_operations on DXVK's own VkDevice.
// DXVK only does so when the GPU supports all three; this probe then confirms
// it by resolving the extension's device functions (vkGetDeviceProcAddr
// returns NULL for commands of extensions the device was not created with).
// Design: re_notes/x64_migration/rt_design_dxvk.md.

#include <vulkan/vulkan_core.h>

struct RtVulkanX64
{
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;

    PFN_vkGetDeviceProcAddr getDeviceProcAddr = nullptr;

    // VK_KHR_acceleration_structure
    PFN_vkCreateAccelerationStructureKHR createAccelerationStructure = nullptr;
    PFN_vkDestroyAccelerationStructureKHR destroyAccelerationStructure = nullptr;
    PFN_vkGetAccelerationStructureBuildSizesKHR getAccelerationStructureBuildSizes = nullptr;
    PFN_vkCmdBuildAccelerationStructuresKHR cmdBuildAccelerationStructures = nullptr;
    PFN_vkGetAccelerationStructureDeviceAddressKHR getAccelerationStructureDeviceAddress = nullptr;

    // Core 1.2 (buffer device address; DXVK requires the feature).
    PFN_vkGetBufferDeviceAddress getBufferDeviceAddress = nullptr;

    // Limits the scene builder needs.
    uint32_t minScratchOffsetAlignment = 0;
    uint64_t maxPrimitiveCount = 0;
    uint64_t maxInstanceCount = 0;
    char deviceName[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE] = {};
};

// Effective scaling for this frame, from [Video] RayTracingQuality (presets
// 0-3) or the Custom values (4).
struct RtScalingX64
{
    int resolutionPercent;   // of the 3D render size
    int raysPerPixel;
    int maxDistance;         // game units
};

// Called from Hook_CreateDevice after the DXVK Vulkan handles are resolved.
// Safe to call when RayTracing is off (does nothing) or on non-DXVK devices.
extern "C" void InitRayTracingForDeviceX64();

// True once the probe confirmed ray queries on DXVK's device this session.
bool IsRayTracingAvailableX64();

// Resolved handles/functions; only valid when IsRayTracingAvailableX64().
const RtVulkanX64& GetRtVulkanX64();

RtScalingX64 GetRtScalingX64();
