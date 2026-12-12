/**
 * @file d3d12-device.h
 * @brief Factory for native D3D12 rendering.
 */

#ifndef XOS_PICASSO_XPU_BACKEND_D3D12_D3D12_DEVICE_H
#define XOS_PICASSO_XPU_BACKEND_D3D12_D3D12_DEVICE_H

#include "../device.h"

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Open a D3D12 target and submission queue.
 * @param width Pixel width.
 * @param height Pixel height.
 * @param host Optional external device and queue.
 * @return Exclusive initialized device.
 * @throws std::runtime_error On native initialization failure.
 */
[[nodiscard]] std::unique_ptr<Device>
MakeD3D12Device(int width, int height, const HostContext& host);

}

#endif
