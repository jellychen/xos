/**
 * @file side-field.cc
 * @brief Measures signed offsets from the nearest oriented support patch.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "side-field.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Keeps the natural domain except for finite segments swept along a line.
 * @param surface Valid plane, axial or parametric support.
 * @param flip Reverse the side measured along the surface normal.
 * @param strip Optional angle or line interval.
 */
SidePatch::SidePatch(Surface surface, bool flip, std::optional<glm::dvec2> strip)
    : surface_(std::move(surface)), projector_(surface_), domain_(surface_.Domain()), flip_(flip) {
    if (strip) {
        domain_.range_[surface_.CylinderSupport() ? 0 : 1] = strip;
    }
}

/**
 * @brief Chooses the nearer end of a periodic strip across its parameter seam.
 * @param point World position.
 * @return Distance used to break ties and signed side used for classification.
 */
std::optional<glm::dvec2> SidePatch::Measure(glm::dvec3 point) const noexcept {
    /*
     * A swept cylinder spans the entire axis. Translate the probe to its base
     * section so the finite display height never changes nearest-patch ordering.
     */
    if (const auto* axis = surface_.CylinderSupport()) {
        point -= glm::dot(point - axis->origin_, axis->z_) * axis->z_;
    }
    auto uv = projector_.Project(point, std::numeric_limits<double>::max());
    if (!uv) {
        return {};
    }
    for (int i = 0; i < 2; ++i) {
        if (!domain_.range_[i]) {
            continue;
        }
        const auto   lo = domain_.range_[i]->x, hi = domain_.range_[i]->y;
        const double period = domain_.period_[i];
        auto&        x      = (*uv)[i];
        if (period > 0.) {
            double offset = std::fmod(x - lo, period);
            x             = lo + (offset < 0. ? offset + period : offset);
            if (x > hi && x - hi > lo + period - x) {
                x -= period;
            }
        }
        x = std::clamp(x, lo, hi);
    }
    const auto jet = surface_.Jet(uv->x, uv->y, 1);
    if (!jet) {
        return {};
    }
    const auto normal = jet->Normal();
    if (!normal) {
        return {};
    }
    const auto delta = point - jet->point_;
    const auto side  = glm::dot(delta, *normal);
    return glm::dvec2(glm::length(delta), flip_ ? -side : side);
}

}
