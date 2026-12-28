/**
 * @file held-curve.cc
 * @brief Evaluates retained edge geometry with its original orientation and parameterization.
 * @details C++20 adaptation of SolidCraft HeldCurve and EdgeExact. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "held-curve.h"
#include "body.h"

#include "solid/curve/recognition.h"

#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Retains a spline by sharing its trim owner, or copies two implicit endpoints.
 * @param edge Native edge index.
 * @return A retained handle or no value for an invalid edge.
 */
std::optional<HeldCurve> Body::EdgeCurve(std::size_t edge) const noexcept {
    const auto& shell = Shell();
    if (edge >= shell.edges_.size()) {
        return {};
    }
    HeldCurve result;
    if (const auto& g = shell.geometry_; g && g->curves_[edge]) {
        result.spline_ = std::shared_ptr<const Curve>(g, &*g->curves_[edge]);
    } else if (shell.seams_) {
        result.line_ = shell.seams_->Line(shell, shell.edges_[edge]);
        if (const auto* span = shell.seams_->Span(shell.edges_[edge])) {
            const auto direction = result.line_[1] - result.line_[0];
            result.line_         = {span->Point(direction, 0.), span->Point(direction, 1.)};
            result.span_         = std::shared_ptr<const Detail::SeamLine>(shell.seams_, span);
        }
    } else {
        const auto ends = *EdgeVertices(edge);
        result.line_    = {shell.vertices_[ends.x], shell.vertices_[ends.y]};
    }
    return result;
}

/**
 * @brief Reads datum candidates without projecting or modifying the underlying curve.
 * @param edge Native edge index.
 * @return Absent for a missing edge, otherwise the two independent recognition results.
 */
std::optional<EdgeDatum> Body::DatumOfEdge(std::size_t edge) const noexcept {
    const auto handle = EdgeCurve(edge);
    if (!handle) {
        return {};
    }
    EdgeDatum result;
    result.line_ = EdgeLine(Shell(), edge);
    if (const auto circle = handle->Circle()) {
        result.circle_ = DatumCircle{circle->center_, circle->axis_, circle->radius_};
    }
    return result;
}

/**
 * @brief Returns the native knot domain, or the implicit line domain.
 * @return Closed parameter range.
 */
glm::dvec2 HeldCurve::Interval() const noexcept {
    return spline_ ? spline_->Space().Range() : glm::dvec2(0., 1.);
}

/**
 * @brief Reads the exact parameter representation even when a named arc is available.
 * @param t Native parameter.
 * @return Position or no value for invalid input.
 */
std::optional<glm::dvec3> HeldCurve::Point(double t) const noexcept {
    const auto range = Interval();
    if (!(t >= range.x && t <= range.y)) {
        return {};
    }
    if (spline_) {
        return spline_->Point(t);
    }
    if (span_) {
        return span_->Point(line_[1] - line_[0], t);
    }
    return (1. - t) * line_[0] + t * line_[1];
}

/**
 * @brief Computes the tangent with the native squared-length cutoff.
 * @param t Native parameter.
 * @return Unit direction or no value for an unusable derivative.
 */
std::optional<glm::dvec3> HeldCurve::Tangent(double t) const noexcept {
    if (spline_) {
        return EdgeTangent(*spline_, t);
    }
    if (!(t >= 0. && t <= 1.)) {
        return {};
    }
    const auto v      = line_[1] - line_[0];
    const auto square = glm::dot(v, v);
    if (!(square >= 1.e-24 && std::isfinite(square))) {
        return {};
    }
    return v / std::sqrt(square);
}

/**
 * @brief Classifies the stored spline without flattening higher-degree curves.
 * @return Line, polyline, circle or general spline.
 */
EdgeKind HeldCurve::Kind() const noexcept {
    if (!spline_ || spline_->Controls().size() == 2) {
        return EdgeKind::LINE;
    }
    if (spline_->Space().Degree() == 1) {
        return EdgeKind::POLYLINE;
    }
    return Circle() ? EdgeKind::CIRCLE : EdgeKind::SPLINE;
}

/**
 * @brief Uses the reference analytic test for clamped quadratic splines.
 * @return Oriented arc, absent for other edges.
 */
std::optional<SpatialArc> HeldCurve::Circle() const noexcept {
    return spline_ ? RecognizeCircle(*spline_) : std::nullopt;
}

/**
 * @brief Keeps an explicit parameter form on every analytically labelled spline.
 * @return Self-contained exchange record with shared immutable storage.
 */
EdgeExact HeldCurve::Exact() const noexcept {
    const auto range = Interval();
    if (!spline_) {
        return {line_, {}, range};
    }
    if (spline_->Controls().size() == 2) {
        const auto a = spline_->Point(range.x), b = spline_->Point(range.y);
        if (a && b) {
            return {
                SpatialLine{*a, *b},
                spline_, range
            };
        }
    }
    if (const auto arc = Circle()) {
        return {*arc, spline_, range};
    }
    return {spline_, {}, range};
}

}
