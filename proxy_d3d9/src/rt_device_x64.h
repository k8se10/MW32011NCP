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

    // Core functions for buffers, memory and one-shot submissions (step 2).
    PFN_vkCreateBuffer createBuffer = nullptr;
    PFN_vkDestroyBuffer destroyBuffer = nullptr;
    PFN_vkGetBufferMemoryRequirements getBufferMemoryRequirements = nullptr;
    PFN_vkAllocateMemory allocateMemory = nullptr;
    PFN_vkFreeMemory freeMemory = nullptr;
    PFN_vkBindBufferMemory bindBufferMemory = nullptr;
    PFN_vkMapMemory mapMemory = nullptr;
    PFN_vkCreateCommandPool createCommandPool = nullptr;
    PFN_vkAllocateCommandBuffers allocateCommandBuffers = nullptr;
    PFN_vkBeginCommandBuffer beginCommandBuffer = nullptr;
    PFN_vkEndCommandBuffer endCommandBuffer = nullptr;
    PFN_vkResetCommandBuffer resetCommandBuffer = nullptr;
    PFN_vkQueueSubmit queueSubmit = nullptr;
    PFN_vkCreateFence createFence = nullptr;
    PFN_vkWaitForFences waitForFences = nullptr;
    PFN_vkResetFences resetFences = nullptr;
    PFN_vkCmdPipelineBarrier cmdPipelineBarrier = nullptr;

    // Compute pipelines and descriptors (step 3, debug view and later passes).
    PFN_vkCreateShaderModule createShaderModule = nullptr;
    PFN_vkDestroyShaderModule destroyShaderModule = nullptr;
    PFN_vkCreateDescriptorSetLayout createDescriptorSetLayout = nullptr;
    PFN_vkDestroyDescriptorSetLayout destroyDescriptorSetLayout = nullptr;
    PFN_vkCreatePipelineLayout createPipelineLayout = nullptr;
    PFN_vkDestroyPipelineLayout destroyPipelineLayout = nullptr;
    PFN_vkCreateComputePipelines createComputePipelines = nullptr;
    PFN_vkDestroyPipeline destroyPipeline = nullptr;
    PFN_vkCreateDescriptorPool createDescriptorPool = nullptr;
    PFN_vkDestroyDescriptorPool destroyDescriptorPool = nullptr;
    PFN_vkAllocateDescriptorSets allocateDescriptorSets = nullptr;
    PFN_vkUpdateDescriptorSets updateDescriptorSets = nullptr;
    PFN_vkCmdBindPipeline cmdBindPipeline = nullptr;
    PFN_vkCmdBindDescriptorSets cmdBindDescriptorSets = nullptr;
    PFN_vkCmdDispatch cmdDispatch = nullptr;
    PFN_vkCmdPushConstants cmdPushConstants = nullptr;
    PFN_vkCmdCopyImageToBuffer cmdCopyImageToBuffer = nullptr;  // step 5 diagnostic: read the engine's AO image
    PFN_vkCmdCopyBufferToImage cmdCopyBufferToImage = nullptr; // step 5: RTAO result into the engine's SSAO image
    // GPU timing (optional; null if unavailable): lets the log separate the RT passes' own GPU time from the CPU wait.
    PFN_vkCreateQueryPool createQueryPool = nullptr;
    PFN_vkDestroyQueryPool destroyQueryPool = nullptr;
    PFN_vkCmdResetQueryPool cmdResetQueryPool = nullptr;
    PFN_vkCmdWriteTimestamp cmdWriteTimestamp = nullptr;
    PFN_vkGetQueryPoolResults getQueryPoolResults = nullptr;
    float timestampPeriodNs = 0.0f; // nanoseconds per timestamp tick
    VkPhysicalDeviceMemoryProperties memoryProperties = {};

    // Limits the scene builder needs.
    uint32_t minScratchOffsetAlignment = 0;
    uint64_t maxPrimitiveCount = 0;
    uint64_t maxInstanceCount = 0;
    char deviceName[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE] = {};
};

// A buffer with its own memory allocation. Host-visible buffers stay mapped.
struct RtBufferX64
{
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    void* mapped = nullptr;
    VkDeviceAddress address = 0; // only when created with SHADER_DEVICE_ADDRESS usage
    VkDeviceSize size = 0;
};

// Creates a buffer on DXVK's device. Device-address usage gets the matching
// allocation flag. Logs and returns false on failure (out is left empty).
bool RtCreateBufferX64(VkDeviceSize size, VkBufferUsageFlags usage, bool hostVisible,
                       RtBufferX64& out, const char* what);
void RtDestroyBufferX64(RtBufferX64& buffer);

// Records commands through `record` into a one-shot command buffer, submits
// it on DXVK's queue (FlushRenderingCommands, LockSubmissionQueue, submit,
// ReleaseSubmissionQueue -- the same sequence DLSS uses, with full memory
// barriers before and after) and waits for it. Call only from the thread
// that drives D3D9 (EndScene). TimedOut means the GPU may still be using
// every resource the commands touched: callers must not free them.
enum class RtSubmitResultX64 { Ok, Failed, TimedOut };
typedef void (*RtRecordFnX64)(VkCommandBuffer cmd, void* ctx);
RtSubmitResultX64 RtSubmitAndWaitX64(void* d3d9Device, RtRecordFnX64 record, void* ctx,
                                     const char* what, uint32_t timeoutMs);

// The VkDevice behind a D3D9 device right now (DXVK interop), or NULL.
// Used to detect a recreated device: the handles cached at the first
// CreateDevice are not refreshed when the game recreates its device.
VkDevice RtQueryVkDeviceOfD3D9X64(void* d3d9Device);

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
