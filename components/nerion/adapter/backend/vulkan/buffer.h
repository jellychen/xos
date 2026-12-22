/**
 * @file buffer.h
 * @brief Owns a coherent mapped Vulkan buffer for uploads or image readback.
 */

#ifndef NXR_ADAPTER_VULKAN_BUFFER_H
#define NXR_ADAPTER_VULKAN_BUFFER_H

#include "context.h"

#include <cstdint>
#include <span>

namespace XOS::Nerion::Detail {

/**
 * @brief Host-mapped Vulkan buffer whose parent device outlives it.
 */
class VulkanBuffer final {
public:

    /**
     * @brief Allocate and map coherent host memory for at least the specified number of bytes.
     */
    VulkanBuffer(const VulkanContext& context, VkDeviceSize size, VkBufferUsageFlags usage);

    /**
     * @brief Release the mapping, native buffer and backing allocation.
     */
    ~VulkanBuffer();

    /**
     * @brief Disallows duplicating ownership of the owned Vulkan resources.
     */
    VulkanBuffer(const VulkanBuffer&) = delete;

    /**
     * @brief Disallows replacing the owned Vulkan resources by copy.
     */
    VulkanBuffer& operator=(const VulkanBuffer&) = delete;

    /**
     * @brief Borrow mapped bytes after the copy's fence has signaled.
     */
    [[nodiscard]] std::span<std::uint8_t> Bytes() noexcept {
        return {static_cast<std::uint8_t*>(mapped_), static_cast<std::size_t>(size_)};
    }

    /**
     * @brief Return the usable byte count recorded when the buffer was allocated.
     */
    [[nodiscard]] VkDeviceSize Size() const noexcept {
        return size_;
    }

    /**
     * @brief Check whether the selected coherent mapping supports fast CPU reads.
     * @return True when Vulkan marks this memory type as host cached.
     */
    [[nodiscard]] bool HostCached() const noexcept {
        return host_cached_;
    }

    /**
     * @brief Native buffer consumed by the transfer or graphics encoder.
     */
    VkBuffer buffer_{VK_NULL_HANDLE};

private:

    /**
     * @brief Release resources acquired before a constructor failure or at normal destruction.
     */
    void Reset() noexcept;

    /**
     * @brief Borrowed parent device.
     */
    const VulkanContext& context_;
    VkDeviceSize         reserved_{};

    /**
     * @brief Bound coherent host memory.
     */
    VkDeviceMemory memory_{VK_NULL_HANDLE};

    /**
     * @brief CPU mapping valid for the lifetime of this buffer.
     */
    void* mapped_{};

    /**
     * @brief Usable capacity in bytes.
     */
    VkDeviceSize size_;

    /**
     * @brief Host cache availability for the selected native memory type.
     */
    bool host_cached_{};
};

}  // namespace XOS::Nerion::Detail
#endif
