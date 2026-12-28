/**
 * @file filter.h
 * @brief Stabilize projected pen motion independently of event and display rates.
 */
#ifndef TS_SCULPTER_STROKE_FILTER_H
#define TS_SCULPTER_STROKE_FILTER_H

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <cmath>

namespace XOS::TS::Sculpter {

/**
 * @brief One allocation-free spatial filter per input stream.
 * @details Reset on contact. Advance only on pointer input so a stationary pen cannot drift.
 */
class StrokeFilter final {
public:

    /**
     * @brief Start exactly under the nib, discarding the previous stroke's history.
     * @param point First contact in the caller's screen units.
     */
    void Reset(glm::dvec2 point) noexcept {
        raw_ = filtered_ = point;
    }

    /**
     * @brief Integrate a first-order filter over a straight input segment.
     * @param point New position in the same units as Reset.
     * @param lag Smoothing distance, zero for exact unfiltered input.
     * @return Brush center with immediate response and a bounded trailing distance.
     */
    [[nodiscard]] glm::dvec2 Move(glm::dvec2 point, double lag) noexcept {
        if (!std::isfinite(point.x) || !std::isfinite(point.y)) {
            return Center();
        }
        if (!(lag > 0.) || !std::isfinite(lag)) {
            Reset(point);
            return point;
        }

        /*
         * Integrating over distance rather than event count makes subdividing
         * the same segment lossless. expm1 retains precision for subpixel moves.
         */
        const auto delta = point - raw_;
        const double length = glm::length(delta);
        if (length > 0.) {
            const double span = length / lag;
            const double gain = -std::expm1(-span);
            filtered_ += gain * (raw_ - filtered_) + (1. - gain / span) * delta;
            raw_ = point;
        }
        return Center();
    }

private:

    /**
     * @brief Pass through part of the motion so short details survive high stabilization.
     * @return Filtered position including the direct quarter of the input.
     */
    [[nodiscard]] glm::dvec2 Center() const noexcept {
        return filtered_ + .25 * (raw_ - filtered_);
    }

    /**
     * @brief Previous contact and integrated center in screen units.
     */
    glm::dvec2 raw_{}, filtered_{};
};

}
#endif
