/**
 * @file surface-pair.cc
 * @brief Evaluates bounded common normal and signed directional surface equations.
 * @details Adapted from NVIDIA USD BRep SmSSNormalizeENFO and SmSurface. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "surface-pair.h"

#include "pair-iteration.h"
#include "roll-chart.h"
#include "solid/nurbs/homogeneous.h"
#include "solid/surface/tensor-evaluator.h"

#include <type_traits>

namespace XOS::TS::Solid {
namespace {

using Point = glm::dvec3;

/**
 * @brief Differentiates a normalized vector in native component order.
 * @param unit Normalized vector.
 * @param length Original length.
 * @param change Derivative before normalization.
 * @return Derivative along one parameter.
 */
Point UnitDerivative(const Point& unit, double length, const Point& change) noexcept {
    return length < 1.e-12 ? change : (change - glm::dot(unit, change) * unit) / length;
}

/**
 * @brief Differentiates the surface cross product before cancellation of the two products.
 * @param p Second patch jet.
 * @param du Partial of its U tangent.
 * @param dv Partial of its V tangent.
 * @return Derivative of the unnormalized normal.
 */
Point CrossDerivative(const SurfaceJet& p, const Point& du, const Point& dv) noexcept {
    Point result;
    for (int i = 0; i < 3; ++i) {
        const int j = (i + 1) % 3, k = (i + 2) % 3;
        result[i] = (du[j] * p.dv_[k] + p.du_[j] * dv[k]) - (du[k] * p.dv_[j] + p.du_[k] * dv[j]);
    }
    return result;
}

/**
 * @brief Fills both rows for each tangent plane using the original gap convention.
 * @param p First surface jet.
 * @param q Second surface jet.
 * @param matrix Four parameter derivatives per equation.
 * @param values Tangent projections of the gap.
 * @return False for a singular normal or tangent.
 */
bool NormalEquations(
    const SurfaceJet&                 p,
    const SurfaceJet&                 q,
    Detail::PairIteration<4>::Matrix& matrix,
    Detail::PairIteration<4>::Row&    values) noexcept {
    auto       gap   = q.point_ - p.point_;
    const auto scale = glm::abs(p.point_);
    if (glm::dot(gap, gap) < 1.e-12 * 1000. * (1. + std::max({scale.x, scale.y, scale.z}))) {
        auto       n         = glm::cross(p.du_, p.dv_);
        const auto magnitude = glm::length(n);
        if (!(magnitude > 0.) || !std::isfinite(magnitude)) {
            return false;
        }
        n /= magnitude;
        gap = q.point_ - (glm::dot(n, gap) > 0. ? p.point_ - n : p.point_ + n);
    }

    const std::array tangents{p.du_, p.dv_, q.du_, q.dv_};
    for (int i = 0; i < 4; ++i) {
        const double length = glm::length(tangents[i]);
        if (!(length >= 1.e-12)) {
            return false;
        }
        const auto unit = tangents[i] / length;
        values[i]       = glm::dot(unit, gap);
        const auto& jet = i < 2 ? p : q;
        for (int j = 0; j < 4; ++j) {
            /*
             * SmSSNormalizeENFO also uses the second V tangent for the
             * position term of row V, column U. Keep its mixed partial.
             */
            const auto position = glm::dot(unit, tangents[i == 3 && j == 2 ? 3 : j]);
            auto       slope    = j < 2 ? -position : position;
            if (i / 2 == j / 2) {
                const auto& partial = i != j ? jet.duv_ : (i % 2 ? jet.dvv_ : jet.duu_);
                slope               = glm::dot(UnitDerivative(unit, length, partial), gap) + slope;
            }
            matrix[i][j] = slope;
        }
    }
    return true;
}

/**
 * @brief Forms the parallel tangent plane and directed displacement equations.
 * @param p First surface jet.
 * @param q Second surface jet.
 * @param offset Current signed multiple of the direction.
 * @param direction Unscaled search vector.
 * @param matrix Derivatives with respect to UV pairs and signed multiple.
 * @param values Two tangent projections and three displacement components.
 * @return False on a degenerate tangent.
 */
bool DirectedEquations(
    const SurfaceJet&                 p,
    const SurfaceJet&                 q,
    double                            offset,
    const Point&                      direction,
    Detail::PairIteration<5>::Matrix& matrix,
    Detail::PairIteration<5>::Row&    values) noexcept {
    if (glm::dot(q.du_, q.du_) < 1.e-24 || glm::dot(q.dv_, q.dv_) < 1.e-24) {
        return false;
    }
    const auto   cross  = glm::cross(q.du_, q.dv_);
    const double length = glm::length(cross);
    const auto   normal = length < 1.e-12 ? Point(0., 0., 1.) : cross / length;
    const auto   nu     = UnitDerivative(normal, length, CrossDerivative(q, q.duu_, q.duv_));
    const auto   nv     = UnitDerivative(normal, length, CrossDerivative(q, q.duv_, q.dvv_));
    for (int i = 0; i < 2; ++i) {
        const auto& tangent = i ? p.dv_ : p.du_;
        const auto  size    = glm::length(tangent);
        if (!(size >= 1.e-12)) {
            return false;
        }
        const auto unit = tangent / size;
        values[i]       = glm::dot(unit, normal);
        matrix[i]       = {
            glm::dot(UnitDerivative(unit, size, i ? p.duv_ : p.duu_), normal),
            glm::dot(UnitDerivative(unit, size, i ? p.dvv_ : p.duv_), normal),
            glm::dot(unit, nu),
            glm::dot(unit, nv),
            0.};
    }
    const auto gap = p.point_ - q.point_ - offset * direction;
    for (int i = 0; i < 3; ++i) {
        values[i + 2] = gap[i];
        matrix[i + 2] = {p.du_[i], p.dv_[i], -q.du_[i], -q.dv_[i], -direction[i]};
    }
    return true;
}

/**
 * @brief Reuses both tensor supports for all steps of one local solve.
 * @tparam N Number of independent variables.
 * @tparam Charts Pair of analytic placements or a null tag for ordinary tensors.
 * @param first Initial point and bounds on the first patch.
 * @param second Initial point and bounds on the second patch.
 * @param charts Analytic cylindrical placements when available.
 * @param boundary Allow termination on a constrained extremum.
 * @param direction Signed separation axis for five equations.
 * @return Solved UVs and re-evaluated distance, absent on failure.
 */
template <int N, class Charts = std::nullptr_t>
std::optional<SurfacePairHit> Search(
    const SurfaceSeed& first,
    const SurfaceSeed& second,
    bool               boundary,
    const Point&       direction,
    Charts             charts = nullptr) noexcept {
    constexpr bool kRoll = !std::is_same_v<Charts, std::nullptr_t>;
    using Iteration      = Detail::PairIteration<N>;
    using Row            = typename Iteration::Row;
    Iteration        iteration;
    Row              initial{};
    const std::array seeds{&first, &second};
    const std::array nets{first.surface_.ControlNet(), second.surface_.ControlNet()};
    for (int k = 0; k < 2; ++k) {
        if (!nets[k]) {
            return {};
        }
        if constexpr (kRoll) {
            if (!charts[k]->Supports(*nets[k])) {
                return {};
            }
        }
        const auto& seed = *seeds[k];
        for (int d = 0; d < 2; ++d) {
            const auto range    = nets[k]->basis_[d].Range();
            const auto interval = seed.bounds_ ? (*seed.bounds_)[d] : range;
            if (!(range.x <= interval.x && interval.x < interval.y && interval.y <= range.y &&
                  interval.x <= seed.uv_[d] && seed.uv_[d] <= interval.y)) {
                return {};
            }
            iteration.low_[2 * k + d]  = interval.x;
            iteration.high_[2 * k + d] = interval.y;
            initial[2 * k + d]         = seed.uv_[d];
        }
    }
    if constexpr (N == 5) {
        iteration.low_[4]  = -1.e20;
        iteration.high_[4] = 1.e20;
    }

    Detail::TensorEvaluator a(*nets[0]), b(*nets[1]);
    const auto              result = iteration.Solve(
        initial,
        boundary,
        [&](const Row& at, typename Iteration::Matrix& matrix, Row& values) noexcept {
            auto p = a.NonzeroTangents({at[0], at[1]});
            auto q = b.NonzeroTangents({at[2], at[3]});
            if (!p || !q) {
                return false;
            }
            if constexpr (kRoll) {
                p->point_ = charts[0]->Point(*nets[0], {at[0], at[1]});
                q->point_ = charts[1]->Point(*nets[1], {at[2], at[3]});
            }
            if constexpr (N == 4) {
                return NormalEquations(*p, *q, matrix, values);
            } else {
                return DirectedEquations(*p, *q, at[4], direction, matrix, values);
            }
        });
    if (!result) {
        return {};
    }
    const auto&    uv = *result;
    SurfacePairHit hit{
        {uv[0], uv[1]},
        {uv[2], uv[3]},
        0.
    };
    Point p, q;
    if constexpr (kRoll) {
        p = charts[0]->Point(*nets[0], hit.first_);
        q = charts[1]->Point(*nets[1], hit.second_);
    } else if (!a.Position(hit.first_, p) || !b.Position(hit.second_, q)) {
        return {};
    }
    hit.distance_ = glm::distance(p, q);
    if (!std::isfinite(hit.distance_)) {
        return {};
    }
    if constexpr (N == 5) {
        if (glm::dot(q - p, direction) < 0.) {
            hit.distance_ = -hit.distance_;
        }
    }
    return hit;
}

}

/**
 * @brief Solves a common normal between two cylindrical rolls in their original frames.
 * @param first First tensor seed and bounds.
 * @param second Second tensor seed and bounds.
 * @param a Analytic position and polar frame of the first surface.
 * @param b Analytic position and polar frame of the second surface.
 * @return Local normal pair or no value on failure.
 */
std::optional<SurfacePairHit> Detail::SolveRollPair(
    const SurfaceSeed& first,
    const SurfaceSeed& second,
    const RollChart&   a,
    const RollChart&   b) noexcept {
    return Search<4>(first, second, false, {}, std::array{&a, &b});
}

/**
 * @brief Finds a local normal or directed separation on two bounded NURBS surfaces.
 * @param first First surface, initial parameter pair and optional search rectangle.
 * @param second Second surface, initial parameter pair and optional search rectangle.
 * @param mode Stationary point or signed directional search.
 * @param direction Finite nonzero direction for a signed solve. Magnitude is preserved.
 * @return Local candidate or no value on failure. No global extremum is implied.
 */
std::optional<SurfacePairHit> SolveSurfacePair(
    const SurfaceSeed& first,
    const SurfaceSeed& second,
    SurfacePairMode    mode,
    glm::dvec3         direction) noexcept {
    switch (mode) {
    case SurfacePairMode::NORMAL:
    case SurfacePairMode::MINIMUM:
    case SurfacePairMode::MAXIMUM:
        return Search<4>(first, second, mode != SurfacePairMode::NORMAL, direction);
    case SurfacePairMode::DIRECTED:
        if (!Detail::Finite(direction) || direction == Point(0.)) {
            return {};
        }
        return Search<5>(first, second, false, direction);
    }
    return {};
}

}
