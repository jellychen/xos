/**
 * @file storage.h
 * @brief Reuse host-coherent Vulkan memory across synchronous submissions.
 */

#ifndef PARALLIX_BACKEND_VULKAN_STORAGE_H
#define PARALLIX_BACKEND_VULKAN_STORAGE_H

#include <cstddef>
#include <memory>

#define VULKAN_HPP_ENABLE_DYNAMIC_LOADER_TOOL 0
#include <vulkan/vulkan_raii.hpp>

namespace XOS::Parallix::Vulkan {
/**
 * @brief Keep the mapping, buffer and device alive in dependency order.
 */
struct Storage {
    /**
     * @brief Device owning the memory and buffer.
     */
    std::shared_ptr<vk::raii::Device> owner_;
    /**
     * @brief Host-coherent device allocation.
     */
    vk::raii::DeviceMemory memory_{nullptr};
    /**
     * @brief Storage buffer used by all aligned slices.
     */
    vk::raii::Buffer buffer_{nullptr};
    /**
     * @brief Base address of the persistent mapping.
     */
    std::byte* data_;
    /**
     * @brief Usable buffer bytes.
     */
    vk::DeviceSize capacity_;
    /**
     * @brief Allocate persistently mapped coherent storage.
     * @param owner Device retained until the buffer and memory are released.
     * @param properties Available device memory types.
     * @param size Requested byte capacity.
     * @throws std::runtime_error For unavailable memory or allocation failure.
     */
    Storage(
        std::shared_ptr<vk::raii::Device>         owner,
        const vk::PhysicalDeviceMemoryProperties& properties,
        vk::DeviceSize                            size);
};
}  // namespace XOS::Parallix::Vulkan

#endif
