/**
 * @file point-raster-limits.h
 * @brief Device size range for fixed-size hardware point primitives.
 */

#ifndef NXR_RENDER_ADAPTER_POINT_RASTER_LIMITS_H
#define NXR_RENDER_ADAPTER_POINT_RASTER_LIMITS_H

namespace XOS::Nerion::Detail {

/**
 * @brief Native point sizes that a device can represent without clamping.
 */
struct PointRasterLimits {
    /**
     * @brief Inclusive point diameter limits in physical framebuffer pixels.
     */
    float minimum_{1};
    float maximum_{1};

    /**
     * @brief Step between supported sizes, or zero when no step is reported.
     */
    float granularity_{};
};

}  // namespace XOS::Nerion::Detail
#endif
