/**
 * @file vulkan-trace-api.cc
 * @brief Resolve the optional Vulkan loader without binding the tracer to it at startup.
 */

#include "vulkan-trace-api.h"
#include "../../trace-exception.h"

#include <stdexcept>
#include <string>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Open Vulkan from the OS or application library path.
 * @return Owned library handle, or null when Vulkan is unavailable.
 */
void* OpenTraceVulkan() {
#if defined(_WIN32)
    return reinterpret_cast<void*>(
        LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32));
#elif defined(__APPLE__)
    if (auto* loader = dlopen("@rpath/libvulkan.1.dylib", RTLD_NOW | RTLD_LOCAL)) {
        return loader;
    }
    if (auto* loader = dlopen("libvulkan.1.dylib", RTLD_NOW | RTLD_LOCAL)) {
        return loader;
    }
    if (auto* loader = dlopen("libvulkan.dylib", RTLD_NOW | RTLD_LOCAL)) {
        return loader;
    }
    if (auto* loader = dlopen("@rpath/libMoltenVK.dylib", RTLD_NOW | RTLD_LOCAL)) {
        return loader;
    }
    return dlopen("libMoltenVK.dylib", RTLD_NOW | RTLD_LOCAL);
#elif defined(__ANDROID__) || defined(__OHOS__)
    return dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
#else
    if (auto* loader = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL)) {
        return loader;
    }
    return dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
#endif
}

/**
 * @brief Release the platform library when the shared dispatch table is destroyed.
 * @param library Open runtime loader.
 */
void CloseTraceVulkan(void* library) noexcept {
#if defined(_WIN32)
    FreeLibrary(reinterpret_cast<HMODULE>(library));
#else
    dlclose(library);
#endif
}

/**
 * @brief Resolve one Vulkan 1.0 API symbol.
 * @param library Open runtime loader.
 * @param name Exported entry name.
 * @return Non-null loader symbol.
 * @throws std::runtime_error If an expected core export is missing.
 */
PFN_vkVoidFunction ResolveTraceVulkan(void* library, const char* name) {
#if defined(_WIN32)
    const auto symbol = GetProcAddress(reinterpret_cast<HMODULE>(library), name);
#else
    const auto symbol = dlsym(library, name);
#endif
    if (!symbol) {
        throw TraceException{
            TraceError::BACKEND_UNAVAILABLE, std::string{"Vulkan loader is missing "} + name};
    }
    return reinterpret_cast<PFN_vkVoidFunction>(symbol);
}

}  // namespace

/**
 * @brief Open the platform loader and bind all Vulkan 1.0 entry points needed by the tracer.
 * @throws std::runtime_error If the optional runtime is not installed or incomplete.
 */
VulkanTraceApi::VulkanTraceApi() {
    library_ = OpenTraceVulkan();
    if (!library_) {
        throw TraceException{
            TraceError::BACKEND_UNAVAILABLE, "Vulkan runtime loader is unavailable"};
    }
    try {
#define NXR_LOAD_VULKAN(member, symbol) \
    member = reinterpret_cast<PFN_##symbol>(ResolveTraceVulkan(library_, #symbol))
        NXR_LOAD_VULKAN(vk_allocate_command_buffers_, vkAllocateCommandBuffers);
        NXR_LOAD_VULKAN(vk_allocate_descriptor_sets_, vkAllocateDescriptorSets);
        NXR_LOAD_VULKAN(vk_allocate_memory_, vkAllocateMemory);
        NXR_LOAD_VULKAN(vk_begin_command_buffer_, vkBeginCommandBuffer);
        NXR_LOAD_VULKAN(vk_bind_buffer_memory_, vkBindBufferMemory);
        NXR_LOAD_VULKAN(vk_cmd_bind_descriptor_sets_, vkCmdBindDescriptorSets);
        NXR_LOAD_VULKAN(vk_cmd_bind_pipeline_, vkCmdBindPipeline);
        NXR_LOAD_VULKAN(vk_cmd_copy_buffer_, vkCmdCopyBuffer);
        NXR_LOAD_VULKAN(vk_cmd_dispatch_, vkCmdDispatch);
        NXR_LOAD_VULKAN(vk_cmd_pipeline_barrier_, vkCmdPipelineBarrier);
        NXR_LOAD_VULKAN(vk_cmd_push_constants_, vkCmdPushConstants);
        NXR_LOAD_VULKAN(vk_create_buffer_, vkCreateBuffer);
        NXR_LOAD_VULKAN(vk_create_command_pool_, vkCreateCommandPool);
        NXR_LOAD_VULKAN(vk_create_compute_pipelines_, vkCreateComputePipelines);
        NXR_LOAD_VULKAN(vk_create_descriptor_pool_, vkCreateDescriptorPool);
        NXR_LOAD_VULKAN(vk_create_descriptor_set_layout_, vkCreateDescriptorSetLayout);
        NXR_LOAD_VULKAN(vk_create_device_, vkCreateDevice);
        NXR_LOAD_VULKAN(vk_create_fence_, vkCreateFence);
        NXR_LOAD_VULKAN(vk_create_instance_, vkCreateInstance);
        NXR_LOAD_VULKAN(vk_create_pipeline_cache_, vkCreatePipelineCache);
        NXR_LOAD_VULKAN(vk_create_pipeline_layout_, vkCreatePipelineLayout);
        NXR_LOAD_VULKAN(vk_create_shader_module_, vkCreateShaderModule);
        NXR_LOAD_VULKAN(vk_destroy_buffer_, vkDestroyBuffer);
        NXR_LOAD_VULKAN(vk_destroy_command_pool_, vkDestroyCommandPool);
        NXR_LOAD_VULKAN(vk_destroy_descriptor_pool_, vkDestroyDescriptorPool);
        NXR_LOAD_VULKAN(vk_destroy_descriptor_set_layout_, vkDestroyDescriptorSetLayout);
        NXR_LOAD_VULKAN(vk_destroy_device_, vkDestroyDevice);
        NXR_LOAD_VULKAN(vk_destroy_fence_, vkDestroyFence);
        NXR_LOAD_VULKAN(vk_destroy_instance_, vkDestroyInstance);
        NXR_LOAD_VULKAN(vk_destroy_pipeline_, vkDestroyPipeline);
        NXR_LOAD_VULKAN(vk_destroy_pipeline_cache_, vkDestroyPipelineCache);
        NXR_LOAD_VULKAN(vk_destroy_pipeline_layout_, vkDestroyPipelineLayout);
        NXR_LOAD_VULKAN(vk_destroy_shader_module_, vkDestroyShaderModule);
        NXR_LOAD_VULKAN(vk_end_command_buffer_, vkEndCommandBuffer);
        NXR_LOAD_VULKAN(
            vk_enumerate_device_extension_properties_, vkEnumerateDeviceExtensionProperties);
        NXR_LOAD_VULKAN(
            vk_enumerate_instance_extension_properties_, vkEnumerateInstanceExtensionProperties);
        NXR_LOAD_VULKAN(vk_enumerate_physical_devices_, vkEnumeratePhysicalDevices);
        NXR_LOAD_VULKAN(vk_free_memory_, vkFreeMemory);
        NXR_LOAD_VULKAN(vk_get_buffer_memory_requirements_, vkGetBufferMemoryRequirements);
        NXR_LOAD_VULKAN(vk_get_device_proc_addr_, vkGetDeviceProcAddr);
        NXR_LOAD_VULKAN(vk_get_device_queue_, vkGetDeviceQueue);
        NXR_LOAD_VULKAN(vk_get_instance_proc_addr_, vkGetInstanceProcAddr);
        NXR_LOAD_VULKAN(
            vk_get_physical_device_memory_properties_, vkGetPhysicalDeviceMemoryProperties);
        NXR_LOAD_VULKAN(vk_get_physical_device_properties_, vkGetPhysicalDeviceProperties);
        NXR_LOAD_VULKAN(
            vk_get_physical_device_queue_family_properties_,
            vkGetPhysicalDeviceQueueFamilyProperties);
        NXR_LOAD_VULKAN(vk_get_pipeline_cache_data_, vkGetPipelineCacheData);
        NXR_LOAD_VULKAN(vk_map_memory_, vkMapMemory);
        NXR_LOAD_VULKAN(vk_queue_submit_, vkQueueSubmit);
        NXR_LOAD_VULKAN(vk_queue_wait_idle_, vkQueueWaitIdle);
        NXR_LOAD_VULKAN(vk_reset_fences_, vkResetFences);
        NXR_LOAD_VULKAN(vk_unmap_memory_, vkUnmapMemory);
        NXR_LOAD_VULKAN(vk_update_descriptor_sets_, vkUpdateDescriptorSets);
        NXR_LOAD_VULKAN(vk_wait_for_fences_, vkWaitForFences);

#undef NXR_LOAD_VULKAN
    } catch (...) {
        CloseTraceVulkan(library_);
        throw;
    }
}

/**
 * @brief Retire the platform loader after its device resources are gone.
 */
VulkanTraceApi::~VulkanTraceApi() {
    CloseTraceVulkan(library_);
}

/**
 * @brief Access the process-wide lazily loaded dispatch functions.
 * @return Ready Vulkan 1.0 dispatch table.
 */
const VulkanTraceApi& GetVulkanTraceApi() {
    static const VulkanTraceApi api;
    return api;
}

}  // namespace XOS::Nerion::Detail
