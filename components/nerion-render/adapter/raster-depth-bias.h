/**
 * @file raster-depth-bias.h
 * @brief Resolved per-draw depth adjustment for filled polygons.
 */

#ifndef NXR_RENDER_ADAPTER_RASTER_DEPTH_BIAS_H
#define NXR_RENDER_ADAPTER_RASTER_DEPTH_BIAS_H

namespace XOS::Nerion::Detail {

/**
 * @brief Bias values passed directly to the native rasterizer. Zero leaves depth unchanged.
 */
struct RasterDepthBias {
    /**
     * @brief Multiplier of the maximum window-space depth slope of the triangle.
     */
    float factor_{};

    /**
     * @brief Constant bias in units of the backend's depth buffer precision.
     */
    float units_{};

    /**
     * @brief Determine whether the hardware needs depth bias enabled for this draw.
     * @return True when either term contributes a potential depth adjustment.
     */
    [[nodiscard]] bool Enabled() const noexcept {
        return factor_ != 0 || units_ != 0;
    }

    /**
     * @brief Compare two resolved biases to avoid resubmitting unchanged native state.
     * @param other Previously bound bias.
     * @return True when both native terms match.
     */
    [[nodiscard]] bool operator==(const RasterDepthBias& other) const noexcept = default;
};

}  // namespace XOS::Nerion::Detail
#endif
