/**
 * @file rect.h
 * @brief Top-left rectangle in logical pixels, relative to the parent view when used as bounds.
 */

#ifndef NXR_RENDER_CORE_RECT_H
#define NXR_RENDER_CORE_RECT_H

#include <cmath>

namespace XOS::Nerion {

/**
 * @brief Top-left rectangle in logical pixels, relative to the parent view when used as bounds.
 */
struct Rect {
    /**
     * @brief Horizontal distance from the parent's left edge.
     */
    float x_{};

    /**
     * @brief Vertical distance from the parent's top edge.
     */
    float y_{};

    /**
     * @brief Horizontal extent.
     */
    float width_{};

    /**
     * @brief Vertical extent.
     */
    float height_{};

    /**
     * @brief Check that the edges are finite and the extent is nonnegative.
     */
    [[nodiscard]] bool IsValid() const noexcept {
        return std::isfinite(x_) && std::isfinite(y_) && std::isfinite(width_) &&
               std::isfinite(height_) && width_ >= 0 && height_ >= 0;
    }
};

}  // namespace XOS::Nerion
#endif
