/**
 * @file segment.cc
 * @brief Places sketch primitives in space while preserving their analytical representation.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "segment.h"

#include "solid/nurbs/homogeneous.h"
#include "solid/sketch/frame.h"

#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Places a directed sketch segment on a world frame.
 * @param segment Input geometry with any borrowed controls valid for the call.
 * @param plane Sketch origin and orthonormal axes.
 * @return Owned line, arc or homogeneous spline, or no value for invalid geometry.
 */
std::optional<PlacedSegment> SegCurve(const SketchSegment& segment, const PlaneForm& plane) {
    if (!Detail::Finite(plane.origin_) || !Detail::Finite(plane.du_) ||
        !Detail::Finite(plane.dv_) || std::abs(glm::dot(plane.du_, plane.du_) - 1.) > 1.e-10 ||
        std::abs(glm::dot(plane.dv_, plane.dv_) - 1.) > 1.e-10 ||
        std::abs(glm::dot(plane.du_, plane.dv_)) > 1.e-10) {
        return {};
    }
    if (const auto* line = std::get_if<PlanarLine>(&segment)) {
        const auto a = PlanePoint(plane, (*line)[0]), b = PlanePoint(plane, (*line)[1]);
        if (!Detail::Finite(a) || !Detail::Finite(b)) {
            return {};
        }
        return SpatialLine{a, b};
    }
    if (const auto* arc = std::get_if<CircularArc>(&segment)) {
        const auto center    = PlanePoint(plane, arc->center_);
        const auto axis      = PlaneNormal(plane);
        const bool clockwise = arc->sweep_ < 0.;
        const auto start     = clockwise ? -arc->start_ : arc->start_;
        const auto end       = start + std::abs(arc->sweep_);
        if (!Detail::Finite(center) ||
            !(arc->radius_ > 0. && std::isfinite(arc->radius_) && std::isfinite(start) &&
              std::isfinite(end) && end > start)) {
            return {};
        }
        return SpatialArc{center, clockwise ? -axis : axis, plane.du_, arc->radius_, start, end};
    }

    std::array<glm::dvec2, 3>   conic;
    std::span<const glm::dvec2> points;
    double                      midWeight = 1.;
    if (const auto* cubic = std::get_if<PlanarCubic>(&segment)) {
        points = *cubic;
    } else if (const auto* part = std::get_if<ConicSegment>(&segment)) {
        if (!(part->weight_ > 0. && std::isfinite(part->weight_))) {
            return {};
        }
        midWeight = part->weight_;
        conic     = {part->start_, part->apex_, part->end_};
        points    = conic;
    } else {
        points = std::get<std::span<const glm::dvec2>>(segment);
    }
    if (points.size() < 2 || points.size() > 10) {
        return {};
    }

    std::vector<glm::dvec4> poles;
    poles.reserve(points.size());
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto w = i == 1 ? midWeight : 1.;
        poles.emplace_back(PlanePoint(plane, points[i]) * w, w);
    }
    auto basis = Basis::Uniform(unsigned(points.size() - 1));
    auto curve = Curve::Adopt(std::move(*basis), std::move(poles));
    if (!curve) {
        return {};
    }
    return std::move(*curve);
}

/**
 * @brief Converts a placed primitive into an exact unit-domain spline.
 * @param segment Owned segment. Move an existing spline to transfer its buffers.
 * @return Spatial spline, or no value for degenerate or unsupported arc geometry.
 */
std::optional<Curve> SegmentSpline(PlacedSegment segment) {
    if (auto* curve = std::get_if<Curve>(&segment)) {
        return std::move(*curve);
    }
    if (const auto* line = std::get_if<SpatialLine>(&segment)) {
        return Curve::LineChecked(line->front(), line->back());
    }
    const auto&      arc   = std::get<SpatialArc>(segment);
    const auto       angle = arc.end_ - arc.start_;
    constexpr double kTurn = 2. * std::numbers::pi;
    if (!(arc.radius_ > 0. && angle > 0. && angle <= kTurn + 1.e-12 &&
          std::abs(glm::dot(arc.axis_, arc.axis_) - 1.) <= 1.e-10 &&
          std::abs(glm::dot(arc.reference_, arc.reference_) - 1.) <= 1.e-10 &&
          std::abs(glm::dot(arc.axis_, arc.reference_)) <= 1.e-12)) {
        return {};
    }
    const auto offset =
        arc.radius_ * (std::cos(arc.start_) * arc.reference_ +
                       std::sin(arc.start_) * glm::cross(arc.axis_, arc.reference_));
    return Curve::Arc(
        arc.center_,
        offset,
        arc.axis_,
        std::abs(angle - kTurn) <= 2.e-15 || angle > kTurn ? kTurn : angle);
}

}
