/**
 * @file frame.cc
 * @brief Projects both hatch coordinates with shared norm bounds.
 * @details C++20 adaptation of SolidCore planar hatching. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "frame.h"

#include "budget.h"
#include "solid/curve/drawing-angle.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Solid::Detail::Hatch {

/**
 * @brief Checks both drawing coordinates against the input and output cap.
 * @param p Point in millimetres.
 * @return True if finite and within the allowed box.
 */
bool InRange(glm::dvec2 p) noexcept {
    return std::abs(p.x) <= 1.e5 && std::abs(p.y) <= 1.e5;
}

/**
 * @brief Builds a frame for a previously admitted family.
 * @param family Origin and tangent angle.
 * @throws Refusal If normalization loses a nonzero component.
 */
Frame::Frame(const HatchFamily& family) : origin_(family.origin_) {
    const auto   direction = DrawingDirection(family.angle_);
    const double scale     = std::max(std::abs(direction.x), std::abs(direction.y));
    Require(scale > 0., "invalid hatch tangent");
    const auto scaled = direction / scale;
    tangent_          = scaled / DrawingLength(scaled);
    for (int j = 0; j < 2; ++j) {
        Require(std::isfinite(tangent_[j]) && (direction[j] == 0. || tangent_[j] != 0.));
    }
    const double x = tangent_.x, y = tangent_.y;
    norm_ = Bound::Product(x, x).Add(Bound::Product(y, y));
    Require(norm_.Sign() == 1);
}

/**
 * @brief Projects a boundary point on both axes.
 * @param point World sketch coordinate.
 * @return Tangent and normal parameter bounds.
 * @throws Refusal If projection is unresolved.
 */
std::pair<Bound, Bound> Frame::Project(glm::dvec2 point) const {
    const auto x = Bound::Sum(point.x, -origin_.x), y = Bound::Sum(point.y, -origin_.y);
    const auto project = [&](double a, double b) {
        return x.Mul({a, a}).Add(y.Mul({b, b})).Div(norm_);
    };
    return {project(tangent_.x, tangent_.y), project(-tangent_.y, tangent_.x)};
}

/**
 * @brief Evaluates a point in world sketch coordinates.
 * @param offset Perpendicular member offset.
 * @param along Signed tangent parameter.
 * @return Finite drawing point.
 * @throws Refusal When the coordinate cap is exceeded.
 */
glm::dvec2 Frame::Point(double offset, double along) const {
    const glm::dvec2 normal{-tangent_.y, tangent_.x};
    const auto       p = origin_ + normal * offset + tangent_ * along;
    Require(InRange(p), "non-finite or excessive hatch output point");
    return p;
}

/**
 * @brief Emits a directed segment with strictly positive forward progress.
 * @param offset Perpendicular member offset.
 * @param first Start parameter.
 * @param last End parameter.
 * @return Ordered stroke endpoints.
 * @throws Refusal When output precision is insufficient.
 */
PlanarLine Frame::Stroke(double offset, double first, double last) const {
    const auto   a = Point(offset, first), b = Point(offset, last), v = b - a;
    const double progress = v.x * tangent_.x + v.y * tangent_.y;
    Require(
        progress > 0. && std::isfinite(progress),
        "positive hatch span loses finite directional progress");
    return {a, b};
}

}
