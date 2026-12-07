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
};

}

#endif
