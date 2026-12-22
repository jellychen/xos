/**
 * @file record-curve.cc
 * @brief Evaluates portable curves and follows guided intersections.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "record-curve.h"

#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::TS::Solid {
namespace {
using XYZ = glm::dvec3;
using UV  = glm::dvec2;

/**
 * @brief Intersects two tangent planes and the plane normal to the guide.
 * @param n First and second surface normals.
 * @param rhs Corresponding signed distances.
 * @param lead Point on the guide.
 * @param along Guide derivative.
 * @return Finite intersection or no value for dependent directions.
 */
std::optional<XYZ> Solve(const std::array<XYZ, 2>& n, UV rhs, XYZ lead, XYZ along) noexcept {
    const auto   bc = glm::cross(n[1], along);
    const auto   ca = glm::cross(along, n[0]), ab = glm::cross(n[0], n[1]);
    const double det = glm::dot(n[0], bc);
    if (!(std::abs(det) > 1.e-12 * glm::length(n[0]) * glm::length(n[1]) * glm::length(along))) {
        return {};
    }
    const auto result = (bc * rhs.x + ca * rhs.y + ab * glm::dot(along, lead)) * (1. / det);
    return Detail::Finite(result) ? std::optional(result) : std::nullopt;
}

}

/**
 * @brief Adopts a line, polyline, ellipse or spline in its own parameters.
 * @param geometry Curve data transferred into the evaluator.
 * @return Evaluator or no value for an invalid primitive.
 */
std::optional<RecordCurve> RecordCurve::Read(RecordGeometry geometry) {
    if (const auto* line = std::get_if<SpatialLine>(&geometry)) {
        if (!Detail::Finite(line->front()) || !Detail::Finite(line->back())) {
            return {};
        }
    } else if (const auto* path = std::get_if<std::vector<XYZ>>(&geometry)) {
        if (path->size() < 2 ||
            !std::ranges::all_of(*path, [](XYZ p) { return Detail::Finite(p); })) {
            return {};
        }
    } else if (const auto* ellipse = std::get_if<SpatialEllipse>(&geometry)) {
        const auto& f = ellipse->frame_;
        const auto  r = ellipse->radii_;
        if (!Detail::Finite(f.origin_) || !Detail::Finite(f.du_) || !Detail::Finite(f.dv_) ||
            !(r.x > 0. && r.y > 0. && std::isfinite(r.x) && std::isfinite(r.y))) {
            return {};
        }
    } else if (std::get<Curve>(geometry).Controls().empty()) {
        return {};
    }
    return RecordCurve(std::move(geometry));
}

/**
 * @brief Preserves the circle tag for exact analytic sweep output.
 * @param frame Center and two unit directions.
 * @param radius Positive circle radius.
 * @return Evaluator or no value for invalid input.
 */
std::optional<RecordCurve> RecordCurve::Circle(const PlaneForm& frame, double radius) {
    auto result = Read(SpatialEllipse{frame, UV(radius)});
    if (result) {
        result->circle_ = true;
    }
    return result;
}

/**
 * @brief Infers the degree from full knots and homogeneous controls.
 * @param knots Full knot sequence.
 * @param controls Weighted coordinates, unit weights for a polynomial spline.
 * @return Evaluator owning both arrays or no value on failure.
 */
std::optional<RecordCurve> RecordCurve::ReadSpline(
    std::vector<double>     knots,
    std::vector<glm::dvec4> controls) {
    if (knots.size() <= controls.size() + 1 ||
        knots.size() - controls.size() - 1 > Basis::MaxDegree()) {
        return {};
    }
    const auto degree = static_cast<unsigned>(knots.size() - controls.size() - 1);
    auto       basis  = Basis::Adopt(degree, std::move(knots));
    if (!basis) {
        return {};
    }
    auto curve = Curve::Adopt(std::move(*basis), std::move(controls));
    return curve ? Read(std::move(*curve)) : std::nullopt;
}

/**
 * @brief Follows a polyline or spline leader along two supporting surfaces.
 * @param leader Approximate parameter guide.
 * @param first First support.
 * @param second Second support.
 * @return Intersection evaluator or no value for a disallowed leader.
 */
std::optional<RecordCurve>
RecordCurve::Intersection(RecordCurve leader, RecordSurface first, RecordSurface second) {
    if (leader.supports_ || !(std::holds_alternative<Curve>(leader.geometry_) ||
                              std::holds_alternative<std::vector<XYZ>>(leader.geometry_))) {
        return {};
    }
    leader.supports_ = std::make_shared<const std::array<RecordSurface, 2>>(
        std::array{std::move(first), std::move(second)});
    return leader;
}

/**
 * @brief Evaluates the stored curve independently of any supporting surfaces.
 * @param t Native parameter.
 * @return Position and derivative of the primitive or intersection leader.
 */
std::optional<SpatialLine> RecordCurve::Evaluate(double t) const noexcept {
    if (!std::isfinite(t)) {
        return {};
    }
    SpatialLine result;
    if (const auto* line = std::get_if<SpatialLine>(&geometry_)) {
        const auto d = line->back() - line->front();
        result       = {line->front() + d * t, d};
    } else if (const auto* path = std::get_if<std::vector<XYZ>>(&geometry_)) {
        const auto& p = *path;
        if (p.size() < 2) {
            return {};
        }
        if (t <= 0.) {
            result = {p.front(), p[1] - p.front()};
        } else if (t + 1. >= static_cast<double>(p.size())) {
            result = {p.back(), p.back() - p[p.size() - 2]};
        } else {
            const auto i = static_cast<std::size_t>(t);
            const auto d = p[i + 1] - p[i];
            result       = {p[i] + d * (t - static_cast<double>(i)), d};
        }
    } else if (const auto* ellipse = std::get_if<SpatialEllipse>(&geometry_)) {
        const auto&  f = ellipse->frame_;
        const auto   r = ellipse->radii_;
        const double c = std::cos(t), s = std::sin(t);
        result = {
            f.origin_ + f.du_ * (r.x * c) + f.dv_ * (r.y * s),
            f.dv_ * (r.y * c) - f.du_ * (r.x * s)};
    } else {
        const auto& curve = std::get<Curve>(geometry_);
        if (curve.Controls().empty()) {
            return {};
        }
        const auto jet = curve.Jet(t, 1);
        if (!jet) {
            return {};
        }
        result = {(*jet)[0], (*jet)[1]};
    }
    if (!Detail::Finite(result[0]) || !Detail::Finite(result[1])) {
        return {};
    }
    return result;
}

/**
 * @brief Evaluates the native curve or a traced surface intersection.
 * @param t Native parameter, in radians for conics.
 * @return Point or no value for invalid parameters or a failed solve.
 */
std::optional<glm::dvec3> RecordCurve::Point(double t) const {
    const auto sample = Evaluate(t);
    if (!sample) {
        return {};
    }
    const auto& [lead, along] = *sample;
    if (!supports_) {
        return lead;
    }
    if (!(glm::dot(along, along) > 0.)) {
        return {};
    }

    /*
     * Reuse each surface's previous foot as its next projection hint.
     * The third plane stays fixed through the guide throughout the solve.
     */
    XYZ                              x = lead;
    std::array<std::optional<UV>, 2> hints{};
    for (unsigned step = 0; step < 64; ++step) {
        std::array<XYZ, 2> normals;
        UV                 distances{};
        for (int i = 0; i < 2; ++i) {
            const auto& surface = (*supports_)[i];
            hints[i] = surface.Project(x, std::numeric_limits<double>::infinity(), hints[i]);
            if (!hints[i]) {
                return {};
            }
            const auto jet = surface.Derivs(*hints[i]);
            if (!jet) {
                return {};
            }
            const auto   normal = glm::cross(jet->du_, jet->dv_);
            const double length = glm::length(normal);
            if (!(length > 1.e-9 && std::isfinite(length))) {
                return {};
            }
            normals[i]   = normal / length;
            distances[i] = glm::dot(normals[i], jet->point_);
        }
        const auto next = Solve(normals, distances, lead, along);
        if (!next) {
            return {};
        }
        if (glm::distance(*next, x) <= 1.e-12 * (1. + glm::length(*next))) {
            return next;
        }
        x = *next;
    }
    return {};
}

/**
 * @brief Evaluates a position and its derivative with respect to the record parameter.
 * @param t Native parameter.
 * @return Point and first derivative or no value for a traced intersection or singular input.
 */
std::optional<SpatialLine> RecordCurve::Derivs(double t) const noexcept {
    return supports_ ? std::nullopt : Evaluate(t);
}

}
