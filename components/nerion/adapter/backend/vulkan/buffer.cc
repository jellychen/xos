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
    : context_(context), size_(size) {
    const auto device = context.device_;
    const VkBufferCreateInfo info{
        .sType       = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size        = size,
        .usage       = usage,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    try {
        CheckVulkan(
            vkCreateBuffer(device, &info, nullptr, &buffer_), "Creating mapped Vulkan buffer");
        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(device, buffer_, &requirements);
        constexpr auto coherent =
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        const auto fallback = context.MemoryType(requirements.memoryTypeBits, coherent);
        auto type = fallback;
        if (usage == VK_BUFFER_USAGE_TRANSFER_DST_BIT) {
            // A readback is consumed by the CPU. Reading write-combined upload memory is slow.
            const auto cached = context.FindMemoryType(
                requirements.memoryTypeBits, coherent | VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
            if (cached != UINT32_MAX) {
                type = cached;
            }
        } else if (usage == (VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT) &&
                   size >= 64 * 1024 && !(context.MemoryFlags(fallback) & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {
            // Immutable mesh streams are written once and fetched for every instance and pass.
            const auto local = context.FindMemoryType(
                requirements.memoryTypeBits, coherent | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            if (local != UINT32_MAX && context.ReserveMappedGeometry(local, requirements.size)) {
                reserved_ = requirements.size;
                type = local;
            }
        }

        // Map before binding. If a preferred heap is full the same unbound buffer
        // can still be backed by ordinary coherent host memory.
        const auto allocate = [&](uint32_t index) {
            const VkMemoryAllocateInfo allocation{
                .sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                .allocationSize  = requirements.size,
                .memoryTypeIndex = index,
            };
            VkDeviceMemory memory{};
            auto status = vkAllocateMemory(device, &allocation, nullptr, &memory);
            if (status != VK_SUCCESS) {
                return status;
            }
            void* mapping{};
            status = vkMapMemory(device, memory, 0, size, 0, &mapping);
            if (status != VK_SUCCESS) {
                vkFreeMemory(device, memory, nullptr);
                return status;
            }
            memory_ = memory;
            mapped_ = mapping;
            return VK_SUCCESS;
        };
        auto status = allocate(type);
        if (type != fallback && (status == VK_ERROR_OUT_OF_DEVICE_MEMORY ||
                                 status == VK_ERROR_OUT_OF_HOST_MEMORY ||
                                 status == VK_ERROR_MEMORY_MAP_FAILED)) {
            if (reserved_) {
                context.ReleaseMappedGeometry(reserved_);
                reserved_ = 0;
            }
            type = fallback;
            status = allocate(type);
        }
        CheckVulkan(status, "Allocating mapped Vulkan buffer");
        host_cached_ = (context.MemoryFlags(type) & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) != 0;
        CheckVulkan(vkBindBufferMemory(device, buffer_, memory_, 0), "Binding mapped Vulkan buffer");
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
    const auto device = context_.device_;
    if (mapped_) {
        vkUnmapMemory(device, memory_);
    }
    vkDestroyBuffer(device, buffer_, nullptr);
    vkFreeMemory(device, memory_, nullptr);
    if (reserved_) {
        context_.ReleaseMappedGeometry(reserved_);
    }
}

}  // namespace XOS::Nerion::Detail
