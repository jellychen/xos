/**
 * @file ruler.h
 * @brief Two world-space anchors independent of camera and document selection.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_RULER_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_RULER_H

#include <array>
#include <algorithm>
#include <cmath>
#include <optional>

namespace XOS::Sr3d::Detail {

/** @brief Share click-click and press-drag measurement without retaining geometry. */
class Ruler final {
public:

    using Point = std::array<float, 3>;
    using Hit   = std::optional<Point>;

    static constexpr float kLabelWidth  = 94;
    static constexpr float kLabelHeight = 24;
    using Screen                        = std::array<float, 2>;

    /**
     * @brief Offset the label along the measurement normal and flip it at a viewport edge.
     * @param a Screen start.
     * @param b Screen end.
     * @param size Available width and height in logical points.
     * @return A safe label origin or no label when its midpoint is offscreen.
     */
    [[nodiscard]] static std::optional<Screen>
    LabelOrigin(Screen a, Screen b, Screen size) noexcept {
        const float mx = (a[0] + b[0]) * .5f;
        const float my = (a[1] + b[1]) * .5f;
        if (mx < 0 || my < 0 || mx >= size[0] || my >= size[1] || size[0] < kLabelWidth + 16 ||
            size[1] < kLabelHeight + 90) {
            return {};
        }
        const float     dx = b[0] - a[0], dy = b[1] - a[1];
        const float     length = std::hypot(dx, dy);
        const float     sign   = dx < 0 ? -1.f : 1.f;
        const float     nx     = length > 0 ? dy * sign / length : 0.f;
        const float     ny     = length > 0 ? -dx * sign / length : -1.f;
        constexpr float w = kLabelWidth * .5f, h = kLabelHeight * .5f;
        const float     support = w * std::abs(nx) + h * std::abs(ny);
        Screen          best{};
        float           clearance = -1;
        for (float side : {1.f, -1.f}) {
            const float offset = side * (support + 10.f);
            const float x      = std::clamp(mx + nx * offset, 8 + w, size[0] - 8 - w);
            const float y      = std::clamp(my + ny * offset, 24 + h, size[1] - 66 - h);
            const float gap    = std::abs((x - mx) * nx + (y - my) * ny);
            if (gap > clearance) {
                clearance = gap;
                best      = {x - w, y - h};
            }
            if (gap >= support + 8.f) {
                break;
            }
        }
        return best;
    }

    /**
     * @brief Start, finish or replace a measurement. A miss clears the overlay.
     * @param hit Closest point on a visible mesh.
     */
    void Press(Hit hit) noexcept {
        if (Pending() && hit) {
            end_   = hit;
            fixed_ = true;
        } else {
            start_ = hit;
            end_.reset();
            fixed_ = false;
        }
    }

    /**
     * @brief Preview a surface target or commit a completed drag.
     * @param hit Empty when the pointer leaves the surface.
     * @param finish Whether this is the final drag sample.
     */
    void Track(Hit hit, bool finish) noexcept {
        if (Pending()) {
            end_   = hit;
            fixed_ = finish && hit.has_value();
        }
    }

    /** @brief Check whether motion needs a ray query. */
    [[nodiscard]] bool Pending() const noexcept {
        return start_ && !fixed_;
    }

    /** @brief Return the stationary world anchor. */
    [[nodiscard]] const Hit& Start() const noexcept {
        return start_;
    }

    /** @brief Return the current surface endpoint, including a preview. */
    [[nodiscard]] const Hit& End() const noexcept {
        return end_;
    }

    /** @brief Return the straight-line model distance in millimetres. */
    [[nodiscard]] double Distance() const noexcept {
        if (!start_ || !end_) {
            return 0;
        }
        const auto& a = *start_;
        const auto& b = *end_;
        return std::hypot(double(a[0]) - b[0], double(a[1]) - b[1], double(a[2]) - b[2]);
    }

private:

    Hit  start_;
    Hit  end_;
    bool fixed_ = false;
};

}
#endif
