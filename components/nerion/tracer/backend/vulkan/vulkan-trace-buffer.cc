/**
 * @file vulkan-trace-buffer.cc
 * @brief Allocate and map trace buffers on the worker's Vulkan device.
 */

#include "vulkan-trace-api.h"
#include "vulkan-trace-buffer.h"
#include "../../trace-exception.h"

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace XOS::Nerion::Detail {

/**
 * @brief Translate a Vulkan failure to an error that can trigger automatic fallback.
 * @param result Status returned by Vulkan.
 * @param operation Operation name to include in the diagnostic.
 * @throws std::runtime_error On a failing status.
 */
void RequireTraceVulkan(VkResult result, const char* operation) {
    if (result != VK_SUCCESS) {
        auto        code   = TraceError::DEVICE_FAILURE;
        const char* reason = "Vulkan status";
        switch (result) {
        case VK_ERROR_DEVICE_LOST:
            code   = TraceError::DEVICE_LOST;
            reason = "VK_ERROR_DEVICE_LOST";
            break;
        case VK_ERROR_OUT_OF_DEVICE_MEMORY:
            code   = TraceError::OUT_OF_MEMORY;
            reason = "VK_ERROR_OUT_OF_DEVICE_MEMORY";
            break;
        case VK_ERROR_OUT_OF_HOST_MEMORY:
            code   = TraceError::OUT_OF_MEMORY;
            reason = "VK_ERROR_OUT_OF_HOST_MEMORY";
            break;
        default: break;
        }
        throw TraceException{
            code,
            std::string{operation} + " failed with " + reason + " (" + std::to_string(result) +
                ")"};
    }
}

/**
 * @brief Destroy all storage while the borrowed device is still alive.
 */
VulkanTraceBuffer::~VulkanTraceBuffer() {
    Reset();
}

/**
 * @brief Release current resources in buffer-before-allocation order.
 */
void VulkanTraceBuffer::Reset() noexcept {
    if (mapped_) {
        GetVulkanTraceApi().vk_unmap_memory_(device_, memory_);
    }
    if (buffer_) {
        GetVulkanTraceApi().vk_destroy_buffer_(device_, buffer_, nullptr);
    }
    if (memory_) {
        GetVulkanTraceApi().vk_free_memory_(device_, memory_, nullptr);
    }
    buffer_ = VK_NULL_HANDLE;
    memory_ = VK_NULL_HANDLE;
    mapped_ = nullptr;
    size_   = 0;
}

/**
 * @brief Choose a physical memory type and allocate a query or acceleration buffer.
 * @param device Borrowed logical device.
 * @param properties Memory description of the chosen physical GPU.
 * @param size Logical byte extent.
 * @param usage Storage and acceleration-structure usage flags.
 * @param host Whether CPU access is required.
 * @param preferred Additional memory flags to select when available.
 * @throws std::runtime_error If allocation or binding fails.
 */
void VulkanTraceBuffer::Create(
    VkDevice                                device,
    const VkPhysicalDeviceMemoryProperties& properties,
    VkDeviceSize                            size,
    VkBufferUsageFlags                      usage,
    bool                                    host,
    VkMemoryPropertyFlags                   preferred) {
    Reset();
    device_ = device;
    size_   = std::max<VkDeviceSize>(size, 16);
    VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buffer.size        = size_;
    buffer.usage       = usage;
    buffer.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    RequireTraceVulkan(
        GetVulkanTraceApi().vk_create_buffer_(device, &buffer, nullptr, &buffer_),
        "vkCreateBuffer");
    VkMemoryRequirements requirements{};
    GetVulkanTraceApi().vk_get_buffer_memory_requirements_(device, buffer_, &requirements);
    const VkMemoryPropertyFlags required =
        host ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
             : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    auto type = properties.memoryTypeCount;
    for (std::uint32_t index = 0; index < properties.memoryTypeCount; ++index) {
        const auto flags = properties.memoryTypes[index].propertyFlags;
        if (!(requirements.memoryTypeBits & (1u << index)) || (flags & required) != required ||
            (flags & VK_MEMORY_PROPERTY_DEVICE_COHERENT_BIT_AMD)) {
            continue;
        }
        if (type == properties.memoryTypeCount) {
            type = index;
        }
        if ((flags & preferred) == preferred) {
            type = index;
            break;
        }
    }
    if (type == properties.memoryTypeCount) {
        throw TraceException{
            TraceError::RESOURCE_LIMIT, "No compatible Vulkan trace buffer memory type"};
    }
    VkMemoryAllocateFlagsInfo flags{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO};
    flags.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocation.pNext = usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT ? &flags : nullptr;
    allocation.allocationSize  = requirements.size;
    allocation.memoryTypeIndex = type;
    RequireTraceVulkan(
        GetVulkanTraceApi().vk_allocate_memory_(device, &allocation, nullptr, &memory_),
        "vkAllocateMemory");
    RequireTraceVulkan(
        GetVulkanTraceApi().vk_bind_buffer_memory_(device, buffer_, memory_, 0),
        "vkBindBufferMemory");
    if (host) {
        RequireTraceVulkan(
            GetVulkanTraceApi().vk_map_memory_(device, memory_, 0, size_, 0, &mapped_),
            "vkMapMemory");
    }
}

/**
 * @brief Resolve a shader address for native acceleration structure builds.
 * @param extension Whether to resolve the Vulkan 1.1 extension entry point.
 * @return Base address of this buffer.
 */
VkDeviceAddress VulkanTraceBuffer::Address(bool extension) const {
    VkBufferDeviceAddressInfo info{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
    info.buffer = buffer_;
    const auto address =
        reinterpret_cast<PFN_vkGetBufferDeviceAddress>(GetVulkanTraceApi().vk_get_device_proc_addr_(
            device_, extension ? "vkGetBufferDeviceAddressKHR" : "vkGetBufferDeviceAddress"));
    const auto deviceAddress = address ? address(device_, &info) : 0;
    if (!deviceAddress) {
        throw TraceException{
            TraceError::DEVICE_FAILURE, "Vulkan returned a null device buffer address"};
    }
    return deviceAddress;
}

}  // namespace XOS::Nerion::Detail
