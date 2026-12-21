/**
 * @file msaa-sample-locations.h
 * @brief Mirrored 4x MSAA sample locations in top-down framebuffer coordinates.
 */

#ifndef NXR_RENDER_ADAPTER_MSAA_SAMPLE_LOCATIONS_H
#define NXR_RENDER_ADAPTER_MSAA_SAMPLE_LOCATIONS_H

#include <array>

namespace XOS::Nerion::Detail {

/**
 * @brief Mirror the standard four-sample positions across the horizontal pixel axis.
 * @details Each pair is a fractional offset from the top-left corner of one pixel.
 * Reflecting Y preserves bottom-up raster coverage on a top-down framebuffer.
 */
inline constexpr std::array<std::array<float, 2>, 4> kMirroredMsaa4xLocations{
    {
     {0.375f, 0.875f},
     {0.875f, 0.625f},
     {0.125f, 0.375f},
     {0.625f, 0.125f},
     }
};

}  // namespace XOS::Nerion::Detail
#endif
