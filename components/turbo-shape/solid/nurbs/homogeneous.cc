/**
 * @file homogeneous.cc
 * @brief Classifies parametric seams in homogeneous control polygons.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "homogeneous.h"

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Requires seams to agree in both Cartesian position and relative weight.
 * @param a First control.
 * @param b Last control.
 * @param extent Scale of the full control net.
 * @return True for coincident controls with compatible parameterization.
 */
bool SameEnd(const glm::dvec4& a, const glm::dvec4& b, double extent) noexcept {
    return extent > 0. && a.w != 0. && b.w != 0. &&
           std::abs(a.w - b.w) <= 1.e-9 * std::max(std::abs(a.w), std::abs(b.w)) &&
           glm::distance(glm::dvec3(a) / a.w, glm::dvec3(b) / b.w) <= 1.e-9 * extent;
}

/**
 * @brief Computes a scale for comparing opposite control rows.
 * @param controls Homogeneous controls.
 * @return Diagonal length, or zero if a finite bounding box cannot be built.
 */
double Extent(std::span<const glm::dvec4> controls) noexcept {
    if (controls.empty()) {
        return 0.;
    }
    glm::dvec3 low{}, high{};
    for (const auto& h : controls) {
        if (h.w == 0.) {
            return 0.;
        }
        const auto p = glm::dvec3(h) / h.w;
        if (!Finite(p)) {
            return 0.;
        }
        if (&h == controls.data()) {
            low = high = p;
        }
        low  = glm::min(low, p);
        high = glm::max(high, p);
    }
    const double extent = glm::distance(low, high);
    return std::isfinite(extent) ? extent : 0.;
}
}

}
