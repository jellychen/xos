/**
 * @file vulkan-loader.h
 * @brief Declares the system Vulkan loader exports used by the Windows raster backend.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_WINDOWS_VULKAN_LOADER_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_WINDOWS_VULKAN_LOADER_H

#include <vulkan/vulkan_core.h>

namespace XOS::Nerion::Detail {

/**
 * @brief Vulkan ABI calls dispatched through the installed Windows loader.
 * @details Keep the list local to the raster backend. Optional extension functions are queried
 *          separately from their device or instance after feature negotiation.
 */
// clang-format off
#define NXR_RENDER_WINDOWS_VULKAN_FUNCTIONS(F) \
    F(vkAcquireNextImageKHR) \
    F(vkAllocateCommandBuffers) \
    F(vkAllocateDescriptorSets) \
    F(vkAllocateMemory) \
    F(vkBeginCommandBuffer) \
    F(vkBindBufferMemory) \
    F(vkBindImageMemory) \
    F(vkCmdBeginRenderPass) \
    F(vkCmdBindDescriptorSets) \
    F(vkCmdBindIndexBuffer) \
    F(vkCmdBindPipeline) \
    F(vkCmdBindVertexBuffers) \
    F(vkCmdBlitImage) \
    F(vkCmdClearColorImage) \
    F(vkCmdCopyBufferToImage) \
    F(vkCmdCopyImage) \
    F(vkCmdCopyImageToBuffer) \
    F(vkCmdDraw) \
    F(vkCmdDrawIndexed) \
    F(vkCmdEndRenderPass) \
    F(vkCmdPipelineBarrier) \
    F(vkCmdPushConstants) \
    F(vkCmdResetQueryPool) \
    F(vkCmdSetBlendConstants) \
    F(vkCmdSetDepthBias) \
    F(vkCmdSetScissor) \
    F(vkCmdSetViewport) \
    F(vkCmdWriteTimestamp) \
    F(vkCreateBuffer) \
    F(vkCreateCommandPool) \
    F(vkCreateDescriptorPool) \
    F(vkCreateDescriptorSetLayout) \
    F(vkCreateDevice) \
    F(vkCreateFence) \
    F(vkCreateFramebuffer) \
    F(vkCreateGraphicsPipelines) \
    F(vkCreateImage) \
    F(vkCreateImageView) \
    F(vkCreateInstance) \
    F(vkCreatePipelineLayout) \
    F(vkCreateQueryPool) \
    F(vkCreateRenderPass) \
    F(vkCreateSampler) \
    F(vkCreateSemaphore) \
    F(vkCreateShaderModule) \
    F(vkCreateSwapchainKHR) \
    F(vkDestroyBuffer) \
    F(vkDestroyCommandPool) \
    F(vkDestroyDescriptorPool) \
    F(vkDestroyDescriptorSetLayout) \
    F(vkDestroyDevice) \
    F(vkDestroyFence) \
    F(vkDestroyFramebuffer) \
    F(vkDestroyImage) \
    F(vkDestroyImageView) \
    F(vkDestroyInstance) \
    F(vkDestroyPipeline) \
    F(vkDestroyPipelineLayout) \
    F(vkDestroyQueryPool) \
    F(vkDestroyRenderPass) \
    F(vkDestroySampler) \
    F(vkDestroySemaphore) \
    F(vkDestroyShaderModule) \
    F(vkDestroySurfaceKHR) \
    F(vkDestroySwapchainKHR) \
    F(vkDeviceWaitIdle) \
    F(vkEndCommandBuffer) \
    F(vkEnumerateDeviceExtensionProperties) \
    F(vkEnumerateInstanceExtensionProperties) \
    F(vkEnumeratePhysicalDevices) \
    F(vkFreeMemory) \
    F(vkGetBufferMemoryRequirements) \
    F(vkGetDeviceProcAddr) \
    F(vkGetDeviceQueue) \
    F(vkGetFenceStatus) \
    F(vkGetImageMemoryRequirements) \
    F(vkGetInstanceProcAddr) \
    F(vkGetPhysicalDeviceFeatures) \
    F(vkGetPhysicalDeviceFormatProperties) \
    F(vkGetPhysicalDeviceImageFormatProperties) \
    F(vkGetPhysicalDeviceMemoryProperties) \
    F(vkGetPhysicalDeviceProperties) \
    F(vkGetPhysicalDeviceQueueFamilyProperties) \
    F(vkGetPhysicalDeviceSurfaceCapabilitiesKHR) \
    F(vkGetPhysicalDeviceSurfaceFormatsKHR) \
    F(vkGetPhysicalDeviceSurfaceSupportKHR) \
    F(vkGetQueryPoolResults) \
    F(vkGetSwapchainImagesKHR) \
    F(vkMapMemory) \
    F(vkQueuePresentKHR) \
    F(vkQueueSubmit) \
    F(vkQueueWaitIdle) \
    F(vkResetCommandBuffer) \
    F(vkResetDescriptorPool) \
    F(vkResetFences) \
    F(vkUnmapMemory) \
    F(vkUpdateDescriptorSets) \
    F(vkWaitForFences)
// clang-format on

/*
 * Each pointer receives the loader trampoline with the exact Vulkan SDK calling convention.
 */
#define NXR_RENDER_DECLARE_VULKAN(name) extern PFN_##name name;
NXR_RENDER_WINDOWS_VULKAN_FUNCTIONS(NXR_RENDER_DECLARE_VULKAN)
#undef NXR_RENDER_DECLARE_VULKAN

/**
 * @brief Load the system graphics runtime on first Vulkan use across all submission threads.
 * @throws std::runtime_error If the system has no compatible loader or required export.
 */
void LoadWindowsVulkan();

}  // namespace XOS::Nerion::Detail
#endif
