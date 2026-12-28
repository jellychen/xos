/**
 * @file roll-step.cc
 * @brief Solves two cylindrical positions and a normal plane in the four original UV coordinates.
 * @details Adapted from NVIDIA USD BRep SmSurface, SmPlane and SmLocalSolveNd. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "roll-step.h"

#include "solid/affine/orthogonal.h"
#include "solid/nurbs/homogeneous.h"
#include "solid/query/pair-iteration.h"
#include "solid/surface/tensor-evaluator.h"

#include <array>
#include <cmath>

namespace XOS::TS::Solid::Detail {
namespace {

using Point     = glm::dvec3;
using UV        = glm::dvec2;
using Iteration = PairIteration<4>;

/**
 * @brief Builds and differentiates the section plane using the placement axes of SmPlane.
 * @param normal Normalized previous tangent.
 * @return Reconstructed plane normal or no value on singular axes.
 */
std::optional<Point> SectionAxis(Point normal) noexcept {
    Point y{}, z;
    if (!OrthogonalFrame(normal, y, z)) {
        return {};
    }
    auto axis = glm::cross(y, z);
    return Unitize(axis) ? std::optional(axis) : std::nullopt;
}

}

/**
 * @brief Refines two roll parameters on a plane through the predicted section.
 * @param first Cylinder supplying the first two unknowns.
 * @param second Cylinder supplying the last two unknowns.
 * @param a Trial coordinates on the first unit square.
 * @param b Trial coordinates on the second unit square.
 * @param normal Plane normal supplied by the previous intersection tangent.
 * @param anchor Point used to anchor the plane before iteration.
 * @param tolerance Positive geometric tolerance before the final gap check.
 * @return Initial Newton candidate before gap correction, or no value on failed convergence.
 */
std::optional<RollStep> RollStep::Solve(
    const FilletRoll& first,
    const FilletRoll& second,
    glm::dvec2        a,
    glm::dvec2        b,
    glm::dvec3        normal,
    Anchor            anchor,
    double            tolerance) noexcept {
    const auto  inside = [](UV uv) { return uv.x >= 0. && uv.x <= 1. && uv.y >= 0. && uv.y <= 1.; };
    const auto* p      = first.surface_.ControlNet();
    const auto* q      = second.surface_.ControlNet();
    if (!p || !q || !first.chart_.Supports(*p) || !second.chart_.Supports(*q) || !inside(a) ||
        !inside(b) || !(tolerance > 0.) || !std::isfinite(4. * tolerance) || !Unitize(normal)) {
        return {};
    }
    const auto axis = SectionAxis(normal);
    if (!axis) {
        return {};
    }
    const auto   left = first.chart_.Point(*p, a), right = second.chart_.Point(*q, b);
    const auto   origin   = anchor == Anchor::FIRST    ? left
                            : anchor == Anchor::SECOND ? right
                                                       : (left + right) / 2.;
    const double constant = -glm::dot(*axis, origin);
    if (!std::isfinite(constant)) {
        return {};
    }

    TensorEvaluator firstTensor(*p), secondTensor(*q);
    const auto      evaluate =
        [&](const Iteration::Row& at, Iteration::Matrix& matrix, Iteration::Row& values) {
            const UV   s{at[0], at[1]}, t{at[2], at[3]};
            const auto u = firstTensor.NonzeroTangents(s), v = secondTensor.NonzeroTangents(t);
            if (!u || !v) {
                return false;
            }
            const auto   f = first.chart_.Point(*p, s), g = second.chart_.Point(*q, t);
            const auto   gap    = f - g;
            const double offset = glm::dot(*axis, f) + constant + glm::dot(*axis, g) + constant;
            if (!Finite(gap) || !std::isfinite(offset)) {
                return false;
            }

            // The reference tests the signed fourth residual before filling the Jacobian.
            if (glm::dot(gap, gap) < 1.e-24 && offset < 1.e-12) {
                values = {};
                return true;
            }
            const std::array tangent{u->du_, u->dv_, v->du_, v->dv_};
            for (int j = 0; j < 4; ++j) {
                if (!(glm::dot(tangent[j], tangent[j]) >= 1.e-24)) {
                    return false;
                }
                for (int i = 0; i < 3; ++i) {
                    matrix[i][j] = j < 2 ? tangent[j][i] : -tangent[j][i];
                }
                matrix[3][j] = glm::dot(*axis, tangent[j]);
            }
            values = {gap.x, gap.y, gap.z, offset};
            return true;
        };

    Iteration iteration;
    iteration.high_.fill(1.);
    const auto answer =
        iteration.Solve<true>({a.x, a.y, b.x, b.y}, false, evaluate, 4. * tolerance);
    if (!answer) {
        return {};
    }
    const auto& result = *answer;
    return RollStep{
        {result[0], result[1]},
        {result[2], result[3]},
        normal
    };
}

}
