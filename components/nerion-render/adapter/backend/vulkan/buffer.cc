/**
 * @file buffer.cc
 * @brief Maps coherent Vulkan transfer memory for CPU readback.
 */

#include "buffer.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Allocate and map coherent host memory for at least the specified number of bytes.
 * @param context Borrowed Vulkan context that must outlive the mapped allocation.
 * @param size Requested number of mapped bytes.
 * @param usage Native usage flags describing the permitted operations.
 */
VulkanBuffer::VulkanBuffer(
    const VulkanContext& context,
    VkDeviceSize         size,
    VkBufferUsageFlags   usage)
    : device_(context.device_), size_(size) {
    const VkBufferCreateInfo info{
        .sType       = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size        = size,
        .usage       = usage,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    try {
        CheckVulkan(
            vkCreateBuffer(device_, &info, nullptr, &buffer_), "Creating mapped Vulkan buffer");
        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(device_, buffer_, &requirements);
        const VkMemoryAllocateInfo allocation{
            .sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .allocationSize  = requirements.size,
            .memoryTypeIndex = context.MemoryType(
                requirements.memoryTypeBits,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT),
        };
        host_cached_ = (context.MemoryFlags(allocation.memoryTypeIndex) &
                        VK_MEMORY_PROPERTY_HOST_CACHED_BIT) != 0;
        CheckVulkan(
            vkAllocateMemory(device_, &allocation, nullptr, &memory_),
            "Allocating Vulkan readback memory");
        CheckVulkan(
            vkBindBufferMemory(device_, buffer_, memory_, 0), "Binding Vulkan readback memory");
        CheckVulkan(
            vkMapMemory(device_, memory_, 0, size, 0, &mapped_), "Mapping Vulkan readback memory");
    } catch (...) {
        Reset();
        throw;
    }
}

/**
 * @brief Release the mapping, native buffer and backing allocation.
 */
VulkanBuffer::~VulkanBuffer() {
    Reset();
}

/**
 * @brief Release resources acquired before a constructor failure or at normal destruction.
 */
void VulkanBuffer::Reset() noexcept {
    if (mapped_) {
        vkUnmapMemory(device_, memory_);
    }
    vkDestroyBuffer(device_, buffer_, nullptr);
    vkFreeMemory(device_, memory_, nullptr);
}

}  // namespace XOS::Nerion::Detail
