/**
 * @file rotation-axis.cc
 * @brief Verifies analytic coaxial supports and constructs right-handed station rings.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "rotation-axis.h"

#include "solid/nurbs/homogeneous.h"
#include "solid/query/axis-match.h"

#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Checks each face of a published closed shell against one analytic axis.
 * @param body Source snapshot with verified incidence.
 * @return Unit line contributed by a cylinder, cone or torus, when unambiguous.
 */
std::optional<RotationAxis> RevolutionAxis(const Body& body) {
    if (!body) {
        return {};
    }
    std::vector<AxisFace> faces;
    faces.reserve(body.Shell().faces_.size());
    for (std::size_t f = 0; f < body.Shell().faces_.size(); ++f) {
        faces.emplace_back(std::cref(body), f);
    }
    const auto result = CommonAxis(faces);
    return result.status_ == AxisStatus::ABOUT ? std::optional(result.axis_) : std::nullopt;
}

/**
 * @brief Uses the projected Y direction, falling back to Z on the Y axis.
 * @param axis Source line.
 * @param level Station along the normalized direction.
 * @param radius Signed radius.
 * @param count Number of samples per turn.
 * @return Finite samples in positive order or failure.
 */
std::optional<std::vector<glm::dvec3>>
PointsRoundAxis(const RotationAxis& axis, double level, double radius, std::size_t count) {
    const auto length2 = glm::dot(axis.direction_, axis.direction_);
    if (!(length2 >= 1e-24 && std::isfinite(length2) && std::isfinite(level) &&
          std::isfinite(radius) && Detail::Finite(axis.origin_))) {
        return {};
    }
    const auto z      = axis.direction_ / std::sqrt(length2);
    const auto center = axis.origin_ + level * z;
    auto       y      = glm::cross(z, glm::dvec3{0., 1., 0.});
    if (glm::dot(y, y) < 1e-24) {
        y = glm::cross(z, glm::dvec3{0., 0., 1.});
    }
    y                         = glm::normalize(y);
    const auto              x = glm::normalize(glm::cross(y, z));
    std::vector<glm::dvec3> points;
    if (!Detail::Finite(center) || count > points.max_size()) {
        return {};
    }
    points.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto angle = 2. * std::numbers::pi * double(i) / double(count);
        const auto p     = center + x * (radius * std::cos(angle)) + y * (radius * std::sin(angle));
        if (!Detail::Finite(p)) {
            return {};
        }
        points.push_back(p);
    }
    return points;
}

}
