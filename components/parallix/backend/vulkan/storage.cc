/**
 * @file storage.cc
 * @brief Bind a reusable buffer to host-coherent Vulkan memory.
 */

#include "storage.h"

#include <stdexcept>
#include <utility>

namespace XOS::Parallix::Vulkan {
namespace {
/**
 * @brief Find directly mappable coherent storage for a synchronous launch.
 * @param properties Memory capabilities of the selected adapter.
 * @param mask Allowed memory types for this allocation.
 * @return Compatible allocation type.
 * @throws std::runtime_error When a staging path is required.
 */
std::uint32_t MemoryType(const vk::PhysicalDeviceMemoryProperties& properties, std::uint32_t mask) {
    constexpr auto kRequired =
        vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent;
    for (std::uint32_t i = 0; i < properties.memoryTypeCount; ++i) {
        if ((mask & (1u << i)) &&
            (properties.memoryTypes[i].propertyFlags & kRequired) == kRequired) {
            return i;
        }
    }
    throw std::runtime_error("No coherent host-visible Vulkan storage");
}

}

/**
 * @brief Allocate persistently mapped coherent storage.
 * @param owner Device retained until the buffer and memory are released.
 * @param properties Available device memory types.
 * @param size Requested byte capacity.
 * @throws std::runtime_error For unavailable memory or allocation failure.
 */
Storage::Storage(
    std::shared_ptr<vk::raii::Device>         owner,
    const vk::PhysicalDeviceMemoryProperties& properties,
    vk::DeviceSize                            size)
    : owner_(std::move(owner)), capacity_(size) {
    const vk::BufferCreateInfo info({}, size, vk::BufferUsageFlagBits::eStorageBuffer);
    buffer_                 = vk::raii::Buffer(*owner_, info);
    const auto requirements = buffer_.getMemoryRequirements();
    const auto type         = MemoryType(properties, requirements.memoryTypeBits);
    memory_ = vk::raii::DeviceMemory(*owner_, vk::MemoryAllocateInfo(requirements.size, type));
    buffer_.bindMemory(*memory_, 0);
    data_ = static_cast<std::byte*>(memory_.mapMemory(0, size));
}
}  // namespace XOS::Parallix::Vulkan
