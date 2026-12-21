/**
 * @file vulkan-trace-buffer.h
 * @brief Vulkan storage buffer ownership for trace queries.
 */

#ifndef NXR_RENDER_TRACER_BACKEND_VULKAN_TRACE_BUFFER_H
#define NXR_RENDER_TRACER_BACKEND_VULKAN_TRACE_BUFFER_H

#include <vulkan/vulkan.h>

namespace XOS::Nerion::Detail {

/**
 * @brief Owns a trace buffer and its memory on a borrowed Vulkan device.
 */
class VulkanTraceBuffer final {
public:

    /**
     * @brief Free the buffer and allocation after the user has synchronized its submissions.
     */
    ~VulkanTraceBuffer();

    /**
     * @brief Start without Vulkan resources.
     */
    VulkanTraceBuffer() = default;

    VulkanTraceBuffer(const VulkanTraceBuffer&)            = delete;
    VulkanTraceBuffer& operator=(const VulkanTraceBuffer&) = delete;

    /**
     * @brief Replace the buffer with a compatible Vulkan allocation.
     * @param device Device which must outlive the allocation.
     * @param properties Physical memory type table.
     * @param size Requested logical byte extent.
     * @param usage Buffer usage flags.
     * @param host True to require persistently mapped coherent memory.
     * @param preferred Additional memory flags to select when available.
     * @throws std::runtime_error On incompatible memory or a Vulkan API error.
     */
    void Create(
        VkDevice                                device,
        const VkPhysicalDeviceMemoryProperties& properties,
        VkDeviceSize                            size,
        VkBufferUsageFlags                      usage,
        bool                                    host,
        VkMemoryPropertyFlags                   preferred = 0);

    /**
     * @brief Release the allocation immediately.
     */
    void Reset() noexcept;

    /**
     * @brief Read the buffer's address when shader-device-address usage was enabled.
     * @param extension Whether to resolve the Vulkan 1.1 extension entry point.
     * @return Nonzero address for a usable assigned buffer.
     * @throws TraceException If the device cannot provide an address.
     */
    [[nodiscard]] VkDeviceAddress Address(bool extension) const;

    /**
     * @brief Retained Vulkan buffer, logical extent and optional mapped address.
     */
    VkBuffer     buffer_{};
    VkDeviceSize size_{};
    void*        mapped_{};

private:

    /**
     * @brief Device borrowed until reset and the owned memory allocation.
     */
    VkDevice       device_{};
    VkDeviceMemory memory_{};
};

/**
 * @brief Convert a Vulkan failure into a trace adapter diagnostic.
 * @param result Return status from a Vulkan function.
 * @param operation Vulkan operation name for diagnostics.
 * @throws std::runtime_error If result differs from VK_SUCCESS.
 */
void RequireTraceVulkan(VkResult result, const char* operation);

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_TRACER_BACKEND_VULKAN_TRACE_BUFFER_H
