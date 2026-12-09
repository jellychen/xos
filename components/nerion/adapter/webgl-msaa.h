/**
 * @file webgl-msaa.h
 * @brief Four-sample WebGL coverage locations in top-down framebuffer coordinates.
 */

#ifndef NXR_ADAPTER_WEBGL_MSAA_H
#define NXR_ADAPTER_WEBGL_MSAA_H

#include <array>

namespace XOS::Nerion::Detail {

/**
 * @brief Mirror the standard four-sample positions across the horizontal pixel axis.
 * @details The four-sample ANGLE canvas uses bottom-up raster coordinates. Reflect the
 * pattern for native top-down rasterizers when matching its display-space resolve.
 */
inline constexpr std::array<std::array<float, 2>, 4> kWebGlSamples{{
    {0.375f, 0.875f},
    {0.875f, 0.625f},
    {0.125f, 0.375f},
    {0.625f, 0.125f},
}};

}  // namespace XOS::Nerion::Detail
#endif
