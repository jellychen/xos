/**
 * @file dawn-device.h
 * @brief Access the queue used exclusively by native WebGPU raster targets.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_WEBGPU_DAWN_DEVICE_H
#define NXR_RENDER_ADAPTER_BACKEND_WEBGPU_DAWN_DEVICE_H

#include "../../../platform/webgpu/dawn-context.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Acquire the device shared by native raster targets.
 * @return Persistent graphics context, initialized on first use.
 * @throws std::runtime_error If hardware initialization fails.
 */
[[nodiscard]] const DawnContext& RasterDawnDevice();

/**
 * @brief Finish previously submitted raster draws without a staging copy.
 * @throws std::runtime_error On queue loss or a failed wait.
 */
void WaitForDawnDraws();

}  // namespace XOS::Nerion::Detail

#endif
