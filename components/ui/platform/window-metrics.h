/**
 * @file window-metrics.h
 * @brief Describes the drawable area of a desktop window.
 */

#ifndef NXR_UI_PLATFORM_WINDOW_METRICS_H
#define NXR_UI_PLATFORM_WINDOW_METRICS_H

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

    /** @brief Actual horizontal density after the compositor rounds its buffer. */
    [[nodiscard]] float GetPixelScaleX() const noexcept {
        return logical_width_ > 0 && pixel_width_ > 0 ? pixel_width_ / logical_width_ : scale_;
    }

    /** @brief Actual vertical density after the compositor rounds its buffer. */
    [[nodiscard]] float GetPixelScaleY() const noexcept {
        return logical_height_ > 0 && pixel_height_ > 0 ? pixel_height_ / logical_height_ : scale_;
    }
};

}

#endif
