/**
 * @file vulkan-device.h
 * @brief Factory for native Vulkan rendering.
 */

#ifndef XOS_PICASSO_XPU_BACKEND_VULKAN_VULKAN_DEVICE_H
#define XOS_PICASSO_XPU_BACKEND_VULKAN_VULKAN_DEVICE_H

#include "../device.h"

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Open a Vulkan target and submission queue.
 * @param width Pixel width.
 * @param height Pixel height.
 * @param host Optional external device and queue.
 * @return Exclusive initialized device.
 * @throws std::runtime_error On native initialization failure.
 */
[[nodiscard]] std::unique_ptr<Device>
MakeVulkanDevice(int width, int height, const HostContext& host);

}

#endif
