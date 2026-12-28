/**
 * @file variable-boundary.h
 * @brief Intersects a clipped planar offset isocurve with the opposite offset.
 * @details Adapted from SMLib StepSolve and LocalCurveIntersect. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_BOUNDARY_H
#define TS_SOLID_BLEND_VARIABLE_BOUNDARY_H

#include "variable-intersection.h"
#include "variable-predict.h"
#include "solid/query/vector-angle.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Residual and derivatives in free isoparameter, opposite U and opposite V order.
 */
struct BoundaryEquations {
    using Row = std::array<double, 3>;
    std::array<Row, 3> jacobian_;
    Row                residual_;
    bool               converged_ = false;

    /**
     * @brief Solves the linearized curve-surface gap.
     * @return Raw step before boundary clamping or no usable direction.
     */
    [[nodiscard]] std::optional<Row> Increment() const noexcept {
        return SolveRows<Row, 3>(jacobian_, {-residual_[0], -residual_[1], -residual_[2]});
    }
};

/**
 * @brief A boundary miss retains the projected parameter and active radius for fallback.
 */
struct VariableBoundary {
    VariableSolution solution_;
    double           deviation_, step_;
};

/**
 * @brief Tries a planar boundary before the five-parameter solve.
 * @param chain Mutable support extensions, original linear spine and current law.
 * @param rails Current contacts and bounded charts.
 * @param step Original unclipped march distance.
 * @param parameter Current spine parameter.
 * @param tolerance Maximum gap, exclusive.
 * @param prediction Joint guess from clipping both supports.
 * @return Hit or measured miss, absent for unsupported geometry or failed evaluation.
 */
[[nodiscard]] inline std::optional<VariableBoundary> IntersectVariableBoundary(
    VariableIntersection&              chain,
    const std::array<VariableRail, 2>& rails,
    double                             step,
    double                             parameter,
    double                             tolerance,
    const VariablePrediction&          prediction) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    if (prediction.blocked_ || !prediction.support_ || *prediction.support_ >= rails.size() ||
        chain.original_.Space().Degree() != 1) {
        return {};
    }
    const unsigned side = *prediction.support_, other = 1 - side;
    auto           uv   = prediction.uv_;
    const auto&    rail = rails[side];
    const unsigned freeAxis =
        std::abs(uv[side].x - rail.low_.x) < 1.e-12 || std::abs(uv[side].x - rail.high_.x) < 1.e-12
            ? 1
            : 0;
    const auto law = [&](double t) {
        return chain.law_.Evaluate(t, chain.interval_, chain.map_, chain.reversed_);
    };
    const auto current = law(parameter);
    if (!current) {
        return {};
    }
    const auto   point  = chain.OffsetPoint(side, uv[side], current->x * chain.signs_[side]);
    const auto   range  = chain.original_.Space().Range();
    const double margin = 2. * (chain.interval_.y - chain.interval_.x);
    if (!point) {
        return {};
    }
    const auto start = std::max(range.x, chain.interval_.x - margin);
    const auto end   = std::min(range.y, chain.interval_.y + margin);
    if (!(start < end)) {
        return {};
    }
    const auto drop = [&]() -> decltype(ClosestPoint(chain.original_, * point)) {
        if (start == range.x && end == range.y) {
            return ClosestPoint(chain.original_, *point);
        }
        const auto segment = chain.original_.Segment(start, end);
        if (!segment) {
            return {};
        }
        return ClosestPoint(*segment, *point);
    }();
    if (!drop) {
        return {};
    }
    const auto radius = law(drop->parameter_);
    if (!radius) {
        return {};
    }
    chain.radius_ = radius->x;

    using Row            = BoundaryEquations::Row;
    const auto& chart    = chain.charts_[side];
    const bool  extended = chart.extendedHigh_.x > chart.extendedLow_.x;
    const auto  low      = extended ? chart.extendedLow_ : chart.low_;
    const auto  high     = extended ? chart.extendedHigh_ : chart.high_;
    const Row   lower{low[freeAxis], rails[other].low_.x, rails[other].low_.y};
    const Row   upper{high[freeAxis], rails[other].high_.x, rails[other].high_.y};
    const Row   seed{uv[side][freeAxis], uv[other].x, uv[other].y};
    const auto  jet = [&](unsigned i) -> std::optional<VariableSupport> {
        auto& support = chain.charts_[i];
        if (!ExtendSupport(support, uv[i])) {
            return {};
        }
        return support.Evaluate(uv[i], radius->x, chain.signs_[i]);
    };
    unsigned   calls    = 0;
    bool       minimize = false;
    double     previous = 0.;
    const auto set      = [&](const Row& x) {
        uv[side][freeAxis] = x[0];
        uv[other]          = {x[1], x[2]};
    };
    const auto scale = [](glm::dvec3 p) {
        return 1. + std::max({std::abs(p.x), std::abs(p.y), std::abs(p.z)});
    };
    const auto perpendicular = [](glm::dvec3 n, glm::dvec3 tangent, double degrees) {
        return glm::dot(n, n) > 1.e-24 && glm::dot(tangent, tangent) > 1.e-24 &&
               std::abs(VectorAngle(n, tangent) - std::numbers::pi / 2.) <
                   degrees * (std::numbers::pi / 180.);
    };
    const auto evaluate = [&](const Row& x,
                              bool       normalize = false) -> std::optional<BoundaryEquations> {
        set(x);
        const auto a = jet(side), b = jet(other);
        if (!a || !b) {
            return {};
        }
        const auto tangent = freeAxis ? a->dv_ : a->du_;
        auto       gap     = b->point_ - a->point_;
        const auto normal  = b->normal_ * chain.signs_[other];
        if (!normalize && ++calls > 10 && glm::dot(gap, gap) > previous &&
            perpendicular(normal, tangent, .5)) {
            minimize = true;
        }
        BoundaryEquations eq;
        if (normalize || minimize) {
            /* On affine supports the second derivatives vanish. */
            if (glm::dot(gap, gap) < 1.e-9 * scale(b->point_)) {
                gap = (glm::dot(normal, gap) >= 0. ? b->point_ + normal : b->point_ - normal) -
                      a->point_;
            }
            const std::array directions{tangent, b->du_, b->dv_};
            for (int i = 0; i < 3; ++i) {
                auto d = directions[i];
                if (normalize) {
                    d /= glm::length(d);
                }
                eq.residual_[i] = glm::dot(d, gap);
                eq.jacobian_[i] = {-glm::dot(d, tangent), glm::dot(d, b->du_), glm::dot(d, b->dv_)};
            }
        } else {
            for (int i = 0; i < 3; ++i) {
                eq.residual_[i] = gap[i];
                eq.jacobian_[i] = {-tangent[i], b->du_[i], b->dv_[i]};
            }
        }
        previous = glm::dot(gap, gap);
        return eq;
    };
    const auto root = SolveVariableRoot<3>(seed, lower, upper, tolerance * 4., evaluate);
    if (!root) {
        return {};
    }
    const auto& x = root->accepted_ ? root->parameters_ : seed;
    set(x);
    const auto a        = jet(side);
    const auto position = [&](unsigned i) {
        return chain.OffsetPoint(i, uv[i], radius->x * chain.signs_[i]);
    };
    const auto b       = position(other);
    const auto surface = jet(other);
    if (!a || !b || !surface) {
        return {};
    }
    double     gap     = glm::length(a->point_ - *b);
    const auto tangent = freeAxis ? a->dv_ : a->du_;
    /* Within five degrees of tangency try the local closest pair. */
    if (perpendicular(surface->normal_ * chain.signs_[other], tangent, 5.)) {
        const auto pair = SolveVariableRoot<3, true>(
            x, lower, upper, 1.e-6, [&](const Row& trial) { return evaluate(trial, true); });
        if (!pair) {
            return {};
        }
        set(x);
        if (pair->accepted_) {
            set(pair->parameters_);
            const auto p = position(side), q = position(other);
            if (!p || !q) {
                return {};
            }
            const double distance = glm::length(*p - *q);
            if (distance < gap || distance < 1.e-12 * scale(*b)) {
                gap = distance;
            } else {
                set(x);
            }
        }
    }
    if (!std::isfinite(gap)) {
        return {};
    }
    const VariableSolution result{
        {uv[0].x, uv[0].y, uv[1].x, uv[1].y, drop->parameter_},
        gap < tolerance
    };
    return VariableBoundary{result, gap, result.accepted_ ? rails[0].Correct(step, uv[0]) : step};
}

/**
 * @brief Tries a planar boundary before the five-parameter solve.
 * @param chain Mutable support extensions, original linear spine and current law.
 * @param rails Current contacts and bounded charts.
 * @param step Original unclipped march distance.
 * @param parameter Current spine parameter.
 * @param tolerance Maximum gap, exclusive.
 * @return Hit or measured miss, absent for unsupported geometry or failed evaluation.
 */
[[nodiscard]] inline std::optional<VariableBoundary> IntersectVariableBoundary(
    VariableIntersection&              chain,
    const std::array<VariableRail, 2>& rails,
    double                             step,
    double                             parameter,
    double                             tolerance) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    const auto prediction = PredictVariableStep(rails, step);
    if (!prediction) {
        return {};
    }
    return IntersectVariableBoundary(chain, rails, step, parameter, tolerance, *prediction);
}

}

#endif
