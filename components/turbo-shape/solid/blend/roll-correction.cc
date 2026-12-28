/**
 * @file roll-correction.cc
 * @brief Resolves small residual gaps between two nearly tangent cylindrical fillets.
 * @details Adapted from NVIDIA USD BRep SmSSINormalizeENFO and SmLocalSolveNd. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "roll-correction.h"

#include "solid/affine/orthogonal.h"
#include "solid/query/pair-iteration.h"
#include "solid/query/vector-angle.h"
#include "solid/surface/tensor-evaluator.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace XOS::TS::Solid::Detail {
namespace {
using Point  = glm::dvec3;
using Row    = PairIteration<4>::Row;
using Matrix = PairIteration<4>::Matrix;

/**
 * @brief Differentiates the full residual after clipping both samples to the unit domain.
 * @param at Four native UV parameters.
 * @param matrix Receives equations by row and variables by column.
 * @param residual Evaluates the two section and two plane equations at a trial point.
 * @return False if a trial encounters a singularity.
 */
bool SectionJacobian(const Row& at, Matrix& matrix, const auto& residual) noexcept {
    for (int j = 0; j < 4; ++j) {
        const auto step = 1.e-6 * (1. + std::abs(at[j]));
        Row        low = at, high = at, f, g;
        low[j]           = std::max(0., at[j] - step);
        high[j]          = std::min(1., at[j] + step);
        const auto delta = high[j] - low[j];
        if (delta < 1.e-12 || !residual(low, f) || !residual(high, g)) {
            return false;
        }
        for (int i = 0; i < 4; ++i) {
            matrix[i][j] = (g[i] - f[i]) / delta;
        }
    }
    return true;
}

/**
 * @brief Forms the two section orthogonality constraints and the two plane distances.
 * @param x Position on the first roll.
 * @param y Position on the second roll.
 * @param p First unit surface normal.
 * @param q Second unit surface normal.
 * @param axis Unit plane normal.
 * @param constant Plane constant through the initial first point.
 * @return Residuals in native solver order.
 */
Row SectionValues(Point x, Point y, Point p, Point q, Point axis, double constant) noexcept {
    auto       gap   = y - x;
    const auto scale = glm::abs(x);
    const auto limit = 1.e-12 * 1000. * (1. + std::max({scale.x, scale.y, scale.z}));
    if (glm::dot(gap, gap) < limit) {
        // The shifted point participates in both the gap and the first plane equation.
        const auto average = (glm::dot(p, q) < 0. ? p - q : p + q) / 2.;
        const auto shift   = glm::cross(glm::cross(axis, average), axis);
        x                  = glm::dot(p, gap) > 0. ? x - shift : x + shift;
        gap                = y - x;
    }
    return {
        glm::dot(glm::cross(p, axis), gap),
        glm::dot(glm::cross(q, axis), gap),
        glm::dot(x, axis) + constant,
        glm::dot(y, axis) + constant};
}

}

/**
 * @brief Refines an existing surface intersection candidate on nearly parallel cylinders.
 * @param first First cylindrical support, borrowed for this call.
 * @param second Other cylindrical support, borrowed for this call.
 * @param a Initial UV on the first roll after boundary and plane iteration.
 * @param b Initial UV on the second roll after boundary and plane iteration.
 * @param normal Plane normal already unitized for the initial intersection.
 * @param tolerance Positive final gap limit in model units.
 * @return A measured candidate including its acceptance flag, or no value for invalid data.
 */
std::optional<RollCorrection> RollCorrection::Solve(
    const FilletRoll& first,
    const FilletRoll& second,
    glm::dvec2        a,
    glm::dvec2        b,
    Point             normal,
    double            tolerance) noexcept {
    const auto inside = [](glm::dvec2 uv) {
        return uv.x >= 0. && uv.x <= 1. && uv.y >= 0. && uv.y <= 1.;
    };
    const auto* p = first.surface_.ControlNet();
    const auto* q = second.surface_.ControlNet();
    if (!p || !q || !first.chart_.Supports(*p) || !second.chart_.Supports(*q) || !inside(a) ||
        !inside(b) || !(tolerance > 0.) || !std::isfinite(tolerance) ||
        !(std::abs(glm::dot(normal, normal) - 1.) < 1.e-10)) {
        return {};
    }
    const auto x        = first.chart_.Point(*p, a);
    const auto distance = glm::distance(x, second.chart_.Point(*q, b));
    if (!std::isfinite(distance)) {
        return {};
    }
    RollCorrection result{
        {a, b, distance},
        distance, distance, false, false, distance < tolerance
    };
    if (distance <= 1.e-12) {
        return result;
    }

    TensorEvaluator left(*p), right(*q);
    const auto      normals = [&](const Row& uv, Point& u, Point& v) {
        const auto s = left.NonzeroTangents({uv[0], uv[1]});
        const auto t = right.NonzeroTangents({uv[2], uv[3]});
        if (!s || !t) {
            return false;
        }
        u = glm::cross(s->du_, s->dv_);
        v = glm::cross(t->du_, t->dv_);
        return Unitize(u) && Unitize(v);
    };
    const Row seed{a.x, a.y, b.x, b.y};
    Point     u, v;
    if (!normals(seed, u, v)) {
        return {};
    }
    const double     angle  = VectorAngle(u, v);
    constexpr double kAngle = 3. * std::numbers::pi / 180.;
    if (angle >= kAngle && angle <= std::numbers::pi - kAngle) {
        return result;
    }

    // The second pass unitizes the previous plane normal again and moves the plane.
    if (!Unitize(normal)) {
        return {};
    }
    const auto constant = -glm::dot(x, normal);
    const auto residual = [&](const Row& at, Row& values) {
        Point m, n;
        if (!normals(at, m, n)) {
            return false;
        }
        values = SectionValues(
            first.chart_.Point(*p, {at[0], at[1]}),
            second.chart_.Point(*q, {at[2], at[3]}),
            m,
            n,
            normal,
            constant);
        return true;
    };
    PairIteration<4> iteration;
    iteration.high_.fill(1.);
    const auto solved =
        iteration.Solve(seed, false, [&](const Row& at, Matrix& matrix, Row& values) {
            return residual(at, values) && SectionJacobian(at, matrix, residual);
        });
    auto& best = result.hit_;
    if (solved) {
        result.plane_solved_ = true;
        const glm::dvec2 leftUV{(*solved)[0], (*solved)[1]}, rightUV{(*solved)[2], (*solved)[3]};
        const auto       gap =
            glm::distance(first.chart_.Point(*p, leftUV), second.chart_.Point(*q, rightUV));
        if (gap < best.distance_) {
            best = {leftUV, rightUV, gap};
        }
    }
    result.plane_distance_ = best.distance_;
    if (best.distance_ != 0.) {
        const auto hit = SolveRollPair(
            {first.surface_, best.first_},
            {second.surface_, best.second_},
            first.chart_,
            second.chart_);
        result.normal_solved_ = bool(hit);
        if (hit && hit->distance_ < best.distance_) {
            best = *hit;
        }
    }
    result.accepted_ = best.distance_ < tolerance;
    return result;
}

}
