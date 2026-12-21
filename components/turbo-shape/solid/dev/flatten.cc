/**
 * @file flatten.cc
 * @brief Develops UV curves without changing their traversal order.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "flatten.h"

#include "spiral.h"

#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Develops positive-weight splines with homogeneous controls (uw, vw, 0, w).
 * @param chart Neutral sheet chart.
 * @param curves Native parameter curves in boundary order.
 * @param target Positive error limit for cubic approximations.
 * @param error Optional diagnostic on rejection.
 * @return All edges in input order or no result on any failure.
 */
std::optional<std::vector<FlatEdge>> FlattenCurves(
    const SheetChart&      chart,
    std::span<const Curve> curves,
    double                 target,
    DevelopError*          error) {
    const auto fail = [&](DevelopError why) {
        if (error) {
            *error = why;
        }
        return std::nullopt;
    };
    if (!(target > 0. && std::isfinite(target))) {
        return fail(DevelopError::NOT_CERTIFIED);
    }
    std::vector<FlatEdge> result;
    result.reserve(curves.size());
    const bool linear = chart.HalfAngle() == 0.;
    for (const auto& curve : curves) {
        const auto poles = curve.Controls();
        if (poles.size() < 2) {
            return fail(DevelopError::UNSUPPORTED);
        }
        for (const auto& h : poles) {
            if (h.z != 0. || !(h.w > 0.)) {
                return fail(DevelopError::UNSUPPORTED);
            }
        }
        if (poles.size() == 2 && poles[0].w == 1. && poles[1].w == 1. &&
            curve.Space().IsClamped()) {
            const glm::dvec2 a(poles[0]), b(poles[1]);
            if (linear || a.x == b.x || a.y == b.y) {
                const auto start = chart.Point(a, error);
                if (!start) {
                    return {};
                }
                const auto end = chart.Point(b, error);
                if (!end) {
                    return {};
                }
                if (linear || a.x == b.x) {
                    result.emplace_back(PlanarLine{*start, *end});
                } else {
                    const double angle  = -std::sin(chart.HalfAngle());
                    const double radius = std::hypot(start->x, start->y),
                                 sweep  = (b.x - a.x) * angle;
                    if (!(radius > 0. && std::isfinite(radius) && std::isfinite(sweep))) {
                        return fail(radius == 0. ? DevelopError::APEX : DevelopError::NOT_FINITE);
                    }
                    result.emplace_back(CircularArc{{}, radius, a.x * angle, sweep});
                }
                continue;
            }
        }
        if (linear) {
            const auto map = chart.Jacobian({});
            if (!map) {
                return fail(DevelopError::NOT_FINITE);
            }
            std::vector<glm::dvec4> transformed;
            transformed.reserve(poles.size());
            for (const auto& h : poles) {
                transformed.emplace_back(*map * glm::dvec2(h), 0., h.w);
            }
            auto edge = Curve::Adopt(Basis(curve.Space()), std::move(transformed));
            if (!edge) {
                return fail(DevelopError::NOT_FINITE);
            }
            result.emplace_back(std::move(*edge));
        } else {
            std::vector<FlatSpan> pieces;
            const auto            status = Detail::DevelopSpiral(chart, curve, target, pieces);
            if (status != DevelopError::NONE) {
                return fail(status);
            }
            result.emplace_back(std::move(pieces));
        }
    }
    if (error) {
        *error = DevelopError::NONE;
    }
    return result;
}

}
