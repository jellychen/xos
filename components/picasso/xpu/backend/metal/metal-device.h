/**
 * @file metal-device.h
 * @brief Factory for the native Apple submission path.
 */

#ifndef XOS_PICASSO_XPU_BACKEND_METAL_METAL_DEVICE_H
#define XOS_PICASSO_XPU_BACKEND_METAL_METAL_DEVICE_H

#include "../device.h"

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Create a persistent Metal color attachment.
 * @param width Pixel width.
 * @param height Pixel height.
 * @param host Optional external device and queue.
 * @return Exclusive Metal renderer.
 * @throws std::runtime_error If allocation or pipeline creation fails.
 */
[[nodiscard]] std::unique_ptr<Device>
MakeMetalDevice(int width, int height, const HostContext& host);

}

#endif
