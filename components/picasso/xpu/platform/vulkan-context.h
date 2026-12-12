/**
 * @file vulkan-context.h
 * @brief Initialize native Vulkan queues independently of render targets.
 */

#ifndef XOS_PICASSO_XPU_PLATFORM_VULKAN_CONTEXT_H
#define XOS_PICASSO_XPU_PLATFORM_VULKAN_CONTEXT_H

#include "../backend/host-context.h"

#include <vulkan/vulkan.hpp>

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Keep the Vulkan device and graphics queue alive together.
 */
struct VulkanContext {
    /**
     * @brief Adopt a validated host pair or open a private graphics queue.
     * @param host Native handles or an empty selection for discovery.
     * @throws std::runtime_error If no compatible queue is available.
     */
    explicit VulkanContext(const HostContext& host);

    /**
     * @brief Private instance left empty when the host supplies the device.
     */
    vk::UniqueInstance instance_;

    /**
     * @brief Private logical device released after its dependent objects.
     */
    vk::UniqueDevice owned_;

    /**
     * @brief Borrowed adapter used to query memory types.
     */
    vk::PhysicalDevice physical_;

    /**
     * @brief Logical device handle valid until private resources are destroyed.
     */
    vk::Device gpu_;

    /**
     * @brief Graphics queue used for command submission without taking ownership.
     */
    vk::Queue queue_;

    /**
     * @brief Queue family used to create the private command pool.
     */
    unsigned family_ = 0;

private:

    /**
     * @brief Create a private graphics device without requiring presentation extensions.
     * @throws std::runtime_error If no suitable queue exists.
     */
    void Open();
};

}

#endif
