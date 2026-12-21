/**
 * @file cylinder.cc
 * @brief Builds cylindrical and tapered walls on a rational quarter-turn parameter scale.
 * @details Adapted from SolidCore geometry and USD BRep SmAxis2Placement. See solid/NOTICE.
 */

#include "cylinder.h"

#include "surface.h"

#include <array>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
/**
 * @brief Computes the generating axis in the order used by SmAxis2Placement.
 * @param frame Orthonormal base before the shell reprojects planar trims.
 * @return Unit axis shared by the tensor net, its support and cap queries.
 */
glm::dvec3 GeneratorAxis(const PlaneForm& frame) noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    const auto&      x = frame.du_;
    const auto&      y = frame.dv_;
    const glm::dvec3 z{x.y * y.z - x.z * y.y, x.z * y.x - x.x * y.z, x.x * y.y - x.y * y.x};
    return z / std::sqrt(z.x * z.x + z.y * z.y + z.z * z.z);
}
}

namespace Detail {
/**
 * @brief Inverts a rational quadratic span using the two half-angle sines.
 * @param frame Orthonormal circle placement.
 * @param point Position projected along the cylinder axis.
 * @return Increasing quarter coordinate, snapped at quadrant boundaries.
 */
std::optional<double> RimParameter(const PlaneForm& frame, const glm::dvec3& point) noexcept {
    const auto p = point - frame.origin_;
    const auto x = glm::dot(p, frame.du_), y = glm::dot(p, frame.dv_);
    if (!std::isfinite(x) || !std::isfinite(y) || (x == 0. && y == 0.)) {
        return {};
    }
    constexpr auto kQuarter = .5 * std::numbers::pi;
    const auto     theta    = std::atan2(y, x);
    const auto     angle    = theta < 0. ? theta + 4. * kQuarter : theta;
    const auto     nearest  = std::round(angle / kQuarter);
    if (std::abs(angle - nearest * kQuarter) < 1e-13) {
        return nearest == 4. ? 0. : nearest;
    }
    const auto sector = std::floor(angle / kQuarter);
    const auto half   = .5 * (angle - sector * kQuarter);
    const auto sine   = std::sin(half);
    return sector + sine / (sine + std::sin(.5 * kQuarter - half));
}

/**
 * @brief Builds the rational spans touched by a possibly unwrapped ring interval.
 * @param frame Orthonormal placement.
 * @param radius Positive radial distance.
 * @param range Native limits with four units per turn.
 * @return Clamped circular segment or failure.
 */
std::optional<Curve> RimCurve(const PlaneForm& frame, double radius, glm::dvec2 range) {
    if (!(radius > 0. && std::isfinite(radius) && range.x >= 0. && range.x < 4. &&
          range.y > range.x && range.y <= range.x + 4.)) {
        return {};
    }

    /*
     * Consecutive axis directions determine the two endpoints and the tangent
     * intersection of each quarter. Reuse the exact first direction at the seam.
     */
    constexpr double kWeight = std::numbers::sqrt2 * .5;
    const std::array axes{frame.du_, frame.dv_, -frame.du_, -frame.dv_};
    const auto       first = unsigned(std::floor(range.x)), last = unsigned(std::ceil(range.y));
    std::array<glm::dvec4, 11> polygon;
    std::vector<double>        knots;
    knots.reserve(4 + 2 * (last - first));
    knots.push_back(first);
    for (unsigned i = first; i <= last; ++i) {
        const auto index = 2 * (i - first);
        const auto a     = frame.origin_ + radius * axes[i % 4];
        polygon[index]   = {a, 1.};
        if (i < last) {
            polygon[index + 1] = glm::dvec4(a + radius * axes[(i + 1) % 4], 1.) * kWeight;
        }
        knots.insert(knots.end(), 2, double(i));
    }
    knots.push_back(last);
    auto space = Basis::Adopt(2, std::move(knots));
    if (!space) {
        return {};
    }
    auto curve = Curve::Create(*space, std::span(polygon).first(space->Count()));
    if (!curve || (first == range.x && last == range.y)) {
        return curve;
    }
    return curve->Segment(range.x, range.y);
}
}

/**
 * @brief Sweeps a rational circular section along its exact cylinder axis.
 * @param frame Orthonormal basis at axial coordinate zero.
 * @param radius Positive radius.
 * @param u Rational longitude covering at most two quarters.
 * @param v Native axial coordinates.
 * @return Verified rational cylinder chart or failure without partial data.
 */
Surface Surface::CylinderPatch(const PlaneForm& frame, double radius, glm::dvec2 u, glm::dvec2 v) {
    if (!(std::abs(glm::length(frame.du_) - 1.) < 1e-12 &&
          std::abs(glm::length(frame.dv_) - 1.) < 1e-12 &&
          std::abs(glm::dot(frame.du_, frame.dv_)) < 1e-12 && u.y - u.x <= 2. && v.x < v.y)) {
        return {};
    }
    const auto axis   = GeneratorAxis(frame);
    const auto rim    = Detail::RimCurve(frame, radius, u);
    const auto height = Basis::Create(1, std::array{v.x, v.x, v.y, v.y});
    if (!rim || !height) {
        return {};
    }
    Tensor net{
        {rim->Space(), *height},
        {}
    };
    net.controls_.reserve(2 * rim->Controls().size());
    for (const auto level : {v.x, v.y}) {
        for (auto p : rim->Controls()) {
            net.controls_.push_back(p + glm::dvec4(level * p.w * axis, 0.));
        }
    }
    auto surface = Nurbs(std::move(net));
    if (surface) {
        surface.linear_ = std::make_shared<const AxialForm>(AxialForm{
            AxialKind::LINEAR, radius, radius, v.y - v.x, frame.origin_, frame.du_, axis});
    }
    return surface;
}

/**
 * @brief Connects two homothetic arcs by their corresponding straight generators.
 * @param frame Orthonormal basis centered on the lower circle.
 * @param radius Lower radius.
 * @param topRadius Upper radius.
 * @param height Positive distance between rim planes.
 * @param u Rational quarter-turn interval.
 * @return Exact bounded chart with a linear radius law.
 */
Surface Surface::FrustumPatch(
    const PlaneForm& frame,
    double           radius,
    double           topRadius,
    double           height,
    glm::dvec2       u) {
    if (radius == topRadius) {
        return CylinderPatch(frame, radius, u, {0., height});
    }
    if (!(height > 0. && std::isfinite(height) && u.y - u.x <= 2. &&
          std::abs(glm::length(frame.du_) - 1.) < 1e-12 &&
          std::abs(glm::length(frame.dv_) - 1.) < 1e-12 &&
          std::abs(glm::dot(frame.du_, frame.dv_)) < 1e-12)) {
        return {};
    }
    const auto axis = GeneratorAxis(frame);
    auto       top  = frame;
    top.origin_ += height * axis;
    const auto lower  = Detail::RimCurve(frame, radius, u);
    const auto upper  = Detail::RimCurve(top, topRadius, u);
    const auto length = Basis::Create(1, std::array{0., 0., height, height});
    if (!lower || !upper || !length || lower->Space() != upper->Space()) {
        return {};
    }
    Tensor net{
        {lower->Space(), *length},
        {}
    };
    net.controls_.reserve(2 * lower->Controls().size());
    for (const auto* rim : {&*lower, &*upper}) {
        const auto row = rim->Controls();
        net.controls_.insert(net.controls_.end(), row.begin(), row.end());
    }
    auto surface = Nurbs(std::move(net));
    if (surface) {
        surface.linear_ = std::make_shared<const AxialForm>(AxialForm{
            AxialKind::LINEAR, radius, topRadius, height, frame.origin_, frame.du_, axis});
    }
    return surface;
}

}
