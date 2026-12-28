/**
 * @file project-rate.h
 * @brief Projects a regular fillet tangent onto a support chart.
 * @details Adapted from SmGeomUtility. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_PROJECT_RATE_H
#define TS_SOLID_BLEND_PROJECT_RATE_H

#include <algorithm>
#include <cmath>
#include <optional>
#include <glm/glm.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Projects a velocity onto two tangent vectors in smgu_VecLinCombTwoVectors order.
 * @param jet Surface derivatives at a crossing.
 * @param tangent Spatial trace direction.
 * @return Two parameter velocities, or no value for a singular system.
 */
template <class Jet>
[[nodiscard]] inline std::optional<glm::dvec2> ProjectRate(
    const Jet& jet,
    glm::dvec3 tangent) noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    const double     a = glm::dot(jet.du_, jet.du_), b = glm::dot(jet.du_, jet.dv_);
    const double     c = glm::dot(jet.dv_, jet.dv_);
    const double     d = glm::dot(jet.du_, tangent), e = glm::dot(jet.dv_, tangent);
    const double     det = a * c - b * b;
    const glm::dvec2 rate{d * c - e * b, a * e - b * d};
    if (det == 0. || !std::isfinite(det) || !std::isfinite(rate.x) || !std::isfinite(rate.y) ||
        std::abs(det) < 1.e-12 * std::max(std::abs(rate.x), std::abs(rate.y))) {
        return {};
    }
    return rate / det;
}

}

#endif
