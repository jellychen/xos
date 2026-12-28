/**
 * @file plane-drop.cc
 * @brief Refines planar Hermite spans by checking distance to surface normals.
 * @details Adapted from NVIDIA SMLib SmSurfaceDropLib and SmSurface. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "plane-drop.h"
#include "sheet-boundary.h"
#include "solid/curve/curve-partition.h"
#include "solid/curve/plane-section.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using UV    = glm::dvec2;
using Point = glm::dvec3;

/**
 * @brief Position and first derivative of a projected curve at one partition point.
 */
struct DropPoint {
    /**
     * @brief Parameter in the spatial edge's original domain.
     */
    double t_;
    /**
     * @brief Planar coordinates and their derivative in increasing parameter direction.
     */
    UV point_, rate_;
};

/**
 * @brief Drops a spatial jet using the plane's orthogonal tangent directions.
 * @param curve Authoritative spatial curve.
 * @param chart Unit-domain support.
 * @param t Native parameter.
 * @param left Take the preceding span at its upper endpoint.
 * @return Endpoint data or no value when the plane cannot represent the point.
 */
std::optional<DropPoint> Sample(const Curve& curve, const PlanarChart& chart, double t, bool left) {
    const auto jet = curve.Jet(t, 1, left);
    if (!jet) {
        return {};
    }
    const auto p  = SheetPoint(chart, (*jet)[0]) / chart.scale_;
    const auto uv = glm::clamp(p, UV(0.), UV(1.));
    if (glm::length((uv - p) * chart.scale_) > ZoneTolerance()) {
        return {};
    }
    const auto& frame = chart.frame_;
    const UV    projected{glm::dot((*jet)[1], frame.du_), glm::dot((*jet)[1], frame.dv_)};
    return DropPoint{t, uv, projected / chart.scale_};
}

/**
 * @brief Tests the same three interior fractions as the general surface drop.
 * @param curve Spatial edge.
 * @param chart Projection plane.
 * @param a Start position and tangent.
 * @param b End position and tangent.
 * @return True if all samples remain within the normal-distance tolerance.
 */
bool Accurate(
    const Curve&       curve,
    const PlanarChart& chart,
    const DropPoint&   a,
    const DropPoint&   b) {
    const auto&  frame  = chart.frame_;
    const auto   normal = glm::normalize(glm::cross(frame.du_, frame.dv_));
    const double width  = b.t_ - a.t_;
    for (double t : {.25, .5, .75}) {
        const auto p = curve.Point(a.t_ + t * width);
        if (!p) {
            return false;
        }
        const double s  = 1. - t;
        const auto   uv = (1. + 2. * t) * s * s * a.point_ + (s * s * t * width) * a.rate_ +
                        (1. + 2. * s) * t * t * b.point_ - (s * t * t * width) * b.rate_;
        const auto q = glm::clamp(uv, UV(0.), UV(1.));
        const auto lifted =
            frame.origin_ + q.x * frame.du_ * chart.scale_.x + q.y * frame.dv_ * chart.scale_.y;
        const auto offset = glm::dot(*p - lifted, normal);
        if (!(glm::distance(lifted + offset * normal, *p) <
              ZoneTolerance() * std::max(1., std::abs(offset)))) {
            return false;
        }
    }
    return true;
}
}

/**
 * @brief Fits a cubic UV trace without changing the spatial edge.
 * @param curve Original edge on the fitted support.
 * @param forward Direction around the face.
 * @param chart Unit-domain plane chart.
 * @return Piecewise cubic trim or no curve on a failed drop.
 */
std::optional<UVSpline> DropPlaneTrim(const Curve& curve, bool forward, const PlanarChart& chart) {
    const auto             range = curve.Space().Range();
    std::vector<double>    knots(4, range.x);
    std::vector<UV>        poles;
    std::vector<DropPoint> stack;
    /*
     * SmSurface drops the curve cache one leaf at a time, even when a whole
     * polynomial span could pass the three-point test without subdivision.
     */
    std::vector<double> ends;
    const auto          append = [&](UV interval, double, std::span<const glm::dvec4>) {
        if (ends.size() <= 3333) {
            ends.push_back(interval.y);
        }
    };
    const double divisor = std::min(250., 30. * double(curve.Space().Knots().size() - 1));
    if (!CurvePartition(15., append).Build(curve, range, divisor) || ends.empty() ||
        ends.size() > 3333 || ends.back() != range.y) {
        return {};
    }
    double start = range.x;
    for (const double end : ends) {
        auto       current = Sample(curve, chart, start, false);
        const auto last    = Sample(curve, chart, end, true);
        if (!current || !last) {
            return {};
        }
        if (poles.empty()) {
            poles.push_back(current->point_);
        } else if (
            glm::length((poles.back() - current->point_) * chart.scale_) >= ZoneTolerance()) {
            return {};
        }
        stack.push_back(*last);
        while (!stack.empty()) {
            if (WorkScope::Cancelled() || poles.size() + 3 > 10000) {
                return {};
            }
            const auto   next  = stack.back();
            const double width = next.t_ - current->t_;
            if (!Accurate(curve, chart, *current, next)) {
                const double mid = .5 * (current->t_ + next.t_);
                if (!(mid > current->t_ && mid < next.t_) || width < (range.y - range.x) / 8000.) {
                    return {};
                }
                const auto split = Sample(curve, chart, mid, false);
                if (!split) {
                    return {};
                }
                stack.push_back(*split);
                continue;
            }
            poles.push_back(current->point_ + (current->rate_ * width) / 3.);
            poles.push_back(next.point_ - (next.rate_ * width) / 3.);
            poles.push_back(next.point_);
            knots.insert(knots.end(), 3, next.t_);
            current = next;
            stack.pop_back();
        }
        start = end;
    }
    knots.push_back(range.y);
    if (!forward) {
        std::ranges::reverse(poles);
        std::ranges::reverse(knots);
        for (auto& k : knots) {
            k = range.x + (range.y - k);
        }
    }
    return UVSpline::Create(knots, poles);
}

}
