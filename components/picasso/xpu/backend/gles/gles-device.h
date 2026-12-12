/**
 * @file gles-device.h
 * @brief Factory for native Gles rendering.
 */

#ifndef XOS_PICASSO_XPU_BACKEND_GLES_GLES_DEVICE_H
#define XOS_PICASSO_XPU_BACKEND_GLES_GLES_DEVICE_H

#include "../device.h"

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Open a Gles target and submission queue.
 * @param width Pixel width.
 * @param height Pixel height.
 * @param host Optional external device and queue.
 * @return Exclusive initialized device.
 * @throws std::runtime_error On native initialization failure.
 */
[[nodiscard]] std::unique_ptr<Device>
MakeGlesDevice(int width, int height, const HostContext& host);

}

#endif
