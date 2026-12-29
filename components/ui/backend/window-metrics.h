/**
 * @file window-metrics.h
 * @brief Describes the drawable area of a desktop window.
 */

#ifndef NXR_UI_BACKEND_WINDOW_METRICS_H
#define NXR_UI_BACKEND_WINDOW_METRICS_H

#include <cmath>

namespace XOS::UI {

/**
 * @brief Couples the physical drawable size to the scale used by layout and events.
 */
struct WindowMetrics {
    /**
     * @brief Drawable width in physical pixels, or zero when unavailable.
     */
    int pixel_width_ = 0;

    /**
     * @brief Drawable height in physical pixels, or zero when unavailable.
     */
    int pixel_height_ = 0;

    /**
     * @brief Physical pixels per logical pixel. Always positive.
     */
    float scale_ = 1;

    /**
     * @brief Refresh rate of the current output in hertz, or zero if unknown.
     */
    float refresh_hz_ = 0;

    /**
     * @brief Native logical width when the compositor supplies it independently of buffer size.
     */
    float logical_width_ = 0;

    /**
     * @brief Native logical height when the compositor supplies it independently of buffer size.
     */
    float logical_height_ = 0;

    /**
     * @brief Reject empty, invalid or unrepresentable layout transforms before issuing any draw.
     * @return True when the window metrics is drawable.
     */
    [[nodiscard]] bool IsDrawable() const noexcept {
        return pixel_width_ > 0 && pixel_height_ > 0 && scale_ > 0 && std::isfinite(scale_) &&
               logical_width_ >= 0 && logical_height_ >= 0 && GetLogicalWidth() > 0 &&
               std::isfinite(GetLogicalWidth()) && GetLogicalHeight() > 0 &&
               std::isfinite(GetLogicalHeight()) && std::isfinite(GetPixelScaleX()) &&
               std::isfinite(GetPixelScaleY());
    }

    /**
     * @brief A refresh-rate change alone does not invalidate pixels or a logical viewport.
     * @param other Instance used for comparison or transfer.
     * @return True if the operation succeeds.
     */
    [[nodiscard]] bool MatchesFrame(const WindowMetrics& other) const noexcept {
        return pixel_width_ == other.pixel_width_ && pixel_height_ == other.pixel_height_ &&
               scale_ == other.scale_ && logical_width_ == other.logical_width_ &&
               logical_height_ == other.logical_height_;
    }

    /**
     * @brief Get the actual width used by layout and local input.
     * @return Logical width before any buffer rounding.
     */
    [[nodiscard]] float GetLogicalWidth() const noexcept {
        return logical_width_ > 0 ? logical_width_ : pixel_width_ / scale_;
    }

    /**
     * @brief Get the actual height used by layout and local input.
     * @return Logical height before any buffer rounding.
     */
    [[nodiscard]] float GetLogicalHeight() const noexcept {
        return logical_height_ > 0 ? logical_height_ : pixel_height_ / scale_;
    }

    /**
     * @brief Actual horizontal density after the compositor rounds its buffer.
     * @return The current pixel scale x.
     */
    [[nodiscard]] float GetPixelScaleX() const noexcept {
        return logical_width_ > 0 && pixel_width_ > 0 ? pixel_width_ / logical_width_ : scale_;
    }

    /**
     * @brief Actual vertical density after the compositor rounds its buffer.
     * @return The current pixel scale y.
     */
    [[nodiscard]] float GetPixelScaleY() const noexcept {
        return logical_height_ > 0 && pixel_height_ > 0 ? pixel_height_ / logical_height_ : scale_;
    }
};

}

#endif
