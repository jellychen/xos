/**
 * @file seam-line.h
 * @brief Retains the analytic and native parameter intervals of a split spatial line.
 * @details Adapted from NVIDIA SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_SEAM_LINE_H
#define TS_SOLID_TOPO_SEAM_LINE_H

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Tracks the source parameterization through successive cuts of one straight edge.
 */
struct SeamLine {
    /**
     * @brief Original anchor, increasing line direction and model units per analytic unit.
     */
    glm::dvec3 origin_;
    glm::dvec3 axis_;
    double     scale_;

    /**
     * @brief Remaining analytic and native bounds in increasing order.
     */
    glm::dvec2 step_;
    glm::dvec2 native_;

    /**
     * @brief Maps a native parameter to the original analytic line.
     * @param parameter Abscissa within the remaining interval.
     * @return Spatial point on the uncut support.
     */
    [[nodiscard]] glm::dvec3 At(double parameter) const noexcept {
        const double step =
            step_.x + (parameter - native_.x) / (native_.y - native_.x) * (step_.y - step_.x);
        return origin_ + axis_ * (step * scale_);
    }

    /**
     * @brief Evaluates in the native interval before converting to the analytic parameter.
     * @param direction Direction of the requested edge walk.
     * @param fraction Normalized distance along the walk.
     * @return Spatial location on the original support.
     */
    [[nodiscard]] glm::dvec3 Point(glm::dvec3 direction, double fraction) const noexcept;
};

}

#endif
