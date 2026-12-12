/**
 * @file vulkan-context.cc
 * @brief Select or borrow a Vulkan graphics queue.
 */

#include "vulkan-context.h"

#include <stdexcept>

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Adopt a validated host pair or open a private graphics queue.
 * @param host Native handles or an empty selection for discovery.
 * @throws std::runtime_error If no compatible queue is available.
 */
VulkanContext::VulkanContext(const HostContext& host) {
    if (host.IsExternal()) {
        physical_           = static_cast<VkPhysicalDevice>(host.context_);
        gpu_                = static_cast<VkDevice>(host.device_);
        queue_              = static_cast<VkQueue>(host.queue_);
        family_             = host.queue_family_;
        const auto families = physical_.getQueueFamilyProperties();
        if (family_ >= families.size() ||
            !(families[family_].queueFlags & vk::QueueFlagBits::eGraphics)) {
            throw std::runtime_error("Vulkan queue family lacks graphics support");
        }
    } else {
        Open();
    }
}

/**
 * @brief Create a private graphics device without requiring presentation extensions.
 * @throws std::runtime_error If no suitable queue exists.
 */
void VulkanContext::Open() {
    instance_ = vk::createInstanceUnique(vk::InstanceCreateInfo{});
    for (auto adapter : instance_->enumeratePhysicalDevices()) {
        if (adapter.getProperties().deviceType == vk::PhysicalDeviceType::eCpu) {
            continue;
        }

        /*
         * Only one queue from a graphics family is needed for both drawing and transfers.
         */
        const auto families = adapter.getQueueFamilyProperties();
        for (unsigned i = 0; i < families.size(); ++i) {
            if (families[i].queueFlags & vk::QueueFlagBits::eGraphics) {
                constexpr float                 kPriority = 1;
                const vk::DeviceQueueCreateInfo request{{}, i, 1, &kPriority};
                owned_    = adapter.createDeviceUnique({{}, 1, &request});
                gpu_      = *owned_;
                physical_ = adapter;
                family_   = i;
                queue_    = gpu_.getQueue(i, 0);
                return;
            }
        }
    }
    throw std::runtime_error("No Vulkan graphics adapter");
}

}
