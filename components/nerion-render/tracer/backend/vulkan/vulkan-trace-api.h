/**
 * @file vulkan-trace-api.h
 * @brief Optional runtime Vulkan loader used by the standalone tracer.
 */

#ifndef NXR_RENDER_TRACER_BACKEND_VULKAN_TRACE_API_H
#define NXR_RENDER_TRACER_BACKEND_VULKAN_TRACE_API_H

#include <vulkan/vulkan.h>

namespace XOS::Nerion::Detail {

/**
 * @brief Holds the Vulkan 1.0 entry points exported by the platform loader.
 */
class VulkanTraceApi final {
public:

    /**
     * @brief Open the optional platform loader; there is no process-start link dependency.
     * @throws std::runtime_error If Vulkan 1.0 entry points cannot be resolved.
     */
    VulkanTraceApi();

    /**
     * @brief Close the loader after its process-wide dispatch table is released.
     */
    ~VulkanTraceApi();

    VulkanTraceApi(const VulkanTraceApi&)            = delete;
    VulkanTraceApi& operator=(const VulkanTraceApi&) = delete;

    /**
     * @brief Required Vulkan 1.0 functions. Newer functions are resolved on their live devices.
     */
    PFN_vkAllocateCommandBuffers                 vk_allocate_command_buffers_{};
    PFN_vkAllocateDescriptorSets                 vk_allocate_descriptor_sets_{};
    PFN_vkAllocateMemory                         vk_allocate_memory_{};
    PFN_vkBeginCommandBuffer                     vk_begin_command_buffer_{};
    PFN_vkBindBufferMemory                       vk_bind_buffer_memory_{};
    PFN_vkCmdBindDescriptorSets                  vk_cmd_bind_descriptor_sets_{};
    PFN_vkCmdBindPipeline                        vk_cmd_bind_pipeline_{};
    PFN_vkCmdCopyBuffer                          vk_cmd_copy_buffer_{};
    PFN_vkCmdDispatch                            vk_cmd_dispatch_{};
    PFN_vkCmdPipelineBarrier                     vk_cmd_pipeline_barrier_{};
    PFN_vkCmdPushConstants                       vk_cmd_push_constants_{};
    PFN_vkCreateBuffer                           vk_create_buffer_{};
    PFN_vkCreateCommandPool                      vk_create_command_pool_{};
    PFN_vkCreateComputePipelines                 vk_create_compute_pipelines_{};
    PFN_vkCreateDescriptorPool                   vk_create_descriptor_pool_{};
    PFN_vkCreateDescriptorSetLayout              vk_create_descriptor_set_layout_{};
    PFN_vkCreateDevice                           vk_create_device_{};
    PFN_vkCreateFence                            vk_create_fence_{};
    PFN_vkCreateInstance                         vk_create_instance_{};
    PFN_vkCreatePipelineCache                    vk_create_pipeline_cache_{};
    PFN_vkCreatePipelineLayout                   vk_create_pipeline_layout_{};
    PFN_vkCreateShaderModule                     vk_create_shader_module_{};
    PFN_vkDestroyBuffer                          vk_destroy_buffer_{};
    PFN_vkDestroyCommandPool                     vk_destroy_command_pool_{};
    PFN_vkDestroyDescriptorPool                  vk_destroy_descriptor_pool_{};
    PFN_vkDestroyDescriptorSetLayout             vk_destroy_descriptor_set_layout_{};
    PFN_vkDestroyDevice                          vk_destroy_device_{};
    PFN_vkDestroyFence                           vk_destroy_fence_{};
    PFN_vkDestroyInstance                        vk_destroy_instance_{};
    PFN_vkDestroyPipeline                        vk_destroy_pipeline_{};
    PFN_vkDestroyPipelineCache                   vk_destroy_pipeline_cache_{};
    PFN_vkDestroyPipelineLayout                  vk_destroy_pipeline_layout_{};
    PFN_vkDestroyShaderModule                    vk_destroy_shader_module_{};
    PFN_vkEndCommandBuffer                       vk_end_command_buffer_{};
    PFN_vkEnumerateDeviceExtensionProperties     vk_enumerate_device_extension_properties_{};
    PFN_vkEnumerateInstanceExtensionProperties   vk_enumerate_instance_extension_properties_{};
    PFN_vkEnumeratePhysicalDevices               vk_enumerate_physical_devices_{};
    PFN_vkFreeMemory                             vk_free_memory_{};
    PFN_vkGetBufferMemoryRequirements            vk_get_buffer_memory_requirements_{};
    PFN_vkGetDeviceProcAddr                      vk_get_device_proc_addr_{};
    PFN_vkGetDeviceQueue                         vk_get_device_queue_{};
    PFN_vkGetInstanceProcAddr                    vk_get_instance_proc_addr_{};
    PFN_vkGetPhysicalDeviceMemoryProperties      vk_get_physical_device_memory_properties_{};
    PFN_vkGetPhysicalDeviceProperties            vk_get_physical_device_properties_{};
    PFN_vkGetPhysicalDeviceQueueFamilyProperties vk_get_physical_device_queue_family_properties_{};
    PFN_vkGetPipelineCacheData                   vk_get_pipeline_cache_data_{};
    PFN_vkMapMemory                              vk_map_memory_{};
    PFN_vkQueueSubmit                            vk_queue_submit_{};
    PFN_vkQueueWaitIdle                          vk_queue_wait_idle_{};
    PFN_vkResetFences                            vk_reset_fences_{};
    PFN_vkUnmapMemory                            vk_unmap_memory_{};
    PFN_vkUpdateDescriptorSets                   vk_update_descriptor_sets_{};
    PFN_vkWaitForFences                          vk_wait_for_fences_{};

private:

    /**
     * @brief Owned loader library handle.
     */
    void* library_{};
};

/**
 * @brief Get the shared runtime dispatch table, loading the Vulkan library on first use.
 * @return Process-wide dispatch table that outlives all trace resources.
 */
[[nodiscard]] const VulkanTraceApi& GetVulkanTraceApi();

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_TRACER_BACKEND_VULKAN_TRACE_API_H
