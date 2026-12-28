/**
 * @file variable-intersection.h
 * @brief Solves a complete planar variable-radius intersection step from its initial state.
 * @details Adapted from SmVariableRadiusFS and SmFilletSphereSolveENFO. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_INTERSECTION_H
#define TS_SOLID_BLEND_VARIABLE_INTERSECTION_H

#include "variable-extend.h"
#include "variable-law.h"
#include "variable-plane.h"
#include "variable-support-extend.h"

#include <type_traits>
#include <utility>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Per-chain scratch geometry for independent Newton trials on two planar supports.
 * @details Extensions persist through rejected trials and the adjusting-plane restart.
 * Keep this state separate from the source body and discard it after evaluation failure.
 */
struct VariableIntersection {
    /* The original spine is immutable and must outlive the solve. */
    const Curve&                 original_;
    std::optional<Curve>         extended_;
    VariableLaw                  law_;
    glm::dvec2                   interval_, map_;
    bool                         reversed_;
    std::array<PlanarSupport, 2> charts_;
    glm::dvec2                   signs_;
    double                       conversion_;

    /* A rejected last trial can still determine the two active offsets. */
    std::optional<double> radius_{};

    /**
     * @brief Evaluates an offset position using the point-only surface branch.
     * @param side Support index in solver order.
     * @param uv Parameter pair on this support.
     * @param distance Signed offset left by the preceding operation.
     * @return Projection input or no value on extension failure.
     */
    [[nodiscard]] std::optional<glm::dvec3>
    OffsetPoint(unsigned side, glm::dvec2 uv, double distance) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
        if (side >= charts_.size()) {
            return {};
        }
        auto& chart = charts_[side];
        if (!ExtendSupport(chart, uv)) {
            return {};
        }
        if (distance != 0.) {
            const auto base = chart.Evaluate(uv, 0., 1.);
            if (!base || !std::isfinite(distance)) {
                return {};
            }
            return base->point_ + distance * base->normal_;
        }
        if (uv.x >= chart.low_.x && uv.x <= chart.high_.x && uv.y >= chart.low_.y &&
            uv.y <= chart.high_.y) {
            return chart.origin_ + uv.x * chart.scale_.x * chart.x_ +
                   uv.y * chart.scale_.y * chart.y_;
        }
        /* A zero offset uses the point-only V-then-U spline reduction. */
        const auto lo = uv - chart.extendedLow_, hi = chart.extendedHigh_ - uv;
        const auto size = lo + hi;
        glm::dvec3 point{};
        for (unsigned i = 0; i < 2; ++i) {
            const auto column =
                (hi.y / size.y) * chart.poles_[2 * i] + (lo.y / size.y) * chart.poles_[2 * i + 1];
            point += ((i ? lo.x : hi.x) / size.x) * column;
        }
        return point;
    }

    /**
     * @brief Initializes the scalar channel and applies the law before Newton iteration.
     * @param point Projection input at the previous offset.
     * @param extension Native parameter extension factor.
     * @return Bounded projection, initial parameter and interval on the current spine.
     */
    [[nodiscard]] std::optional<VariableSeed> Initialize(glm::dvec3 point, double extension) {
        const auto seed = VariableSpineSeed(extended_ ? *extended_ : original_, point, extension);
        if (!seed || !law_.Evaluate(seed->parameter_, interval_, map_, reversed_)) {
            return {};
        }
        return seed;
    }

    /**
     * @brief Evaluates one independent trial in the native support and spine order.
     * @param x Two parameter pairs and the spine parameter.
     * @param plane Current stepping plane updated in place on an adjusting pass.
     * @param adjust Whether to rebuild the plane from the current offsets.
     * @return Equations and convergence decision or no value for invalid geometry.
     */
    [[nodiscard]] std::optional<VariableSystem>
    Evaluate(const VariableSystem::Row& x, glm::dvec4& plane, bool adjust) {
        const auto radius = law_.Evaluate(x[4], interval_, map_, reversed_);
        if (!radius || !(conversion_ > 0.) || !std::isfinite(conversion_)) {
            return {};
        }
        radius_           = radius->x;
        const auto offset = [&](int i, glm::dvec2 uv) -> std::optional<VariableSupport> {
            auto& chart = charts_[i];
            if (!ExtendSupport(chart, uv)) {
                return {};
            }
            return chart.Evaluate(uv, radius->x, signs_[i]);
        };
        const glm::dvec2 uv{x[0], x[1]};
        const auto       a = offset(0, uv);
        if (!a) {
            return {};
        }
        const auto b = offset(1, {x[2], x[3]});
        if (!b) {
            return {};
        }

        const auto domain  = (extended_ ? *extended_ : original_).Space().Range();
        const auto request = RequestVariableSpine(domain, x[4]);
        if (!request) {
            return {};
        }
        if (request->extension_) {
            auto rebuilt = ExtendVariableSpine(original_, *request->extension_);
            if (!rebuilt) {
                return {};
            }
            extended_ = std::move(rebuilt);
        }
        const auto spine =
            VariableSpineJet(extended_ ? *extended_ : original_, request->parameter_);
        if (!spine) {
            return {};
        }
        if (adjust) {
            /* The moving plane queries the second support at the first pair.
             * Keep b from before that query, which may enlarge the second chart.
             */
            const auto alternate = offset(1, uv);
            if (!alternate) {
                return {};
            }
            const auto next = VariableRetryPlane(glm::dvec3(plane), *a, *alternate);
            if (!next) {
                return {};
            }
            plane = *next;
        }
        return VariableEquations(
            *a, *b, {(*spine)[0], (*spine)[1], (*spine)[2]}, radius->y, plane, conversion_);
    }

    /**
     * @brief Samples both offsets with the radius left by the last solver evaluation.
     * @param solution Accepted UV parameters, potentially from an earlier, better trial.
     * @return Both offset positions for the finite difference before the next step.
     */
    [[nodiscard]] std::optional<std::array<glm::dvec3, 2>> OffsetPoints(
        const VariableSolution& solution) {
        if (!solution.accepted_ || !radius_) {
            return {};
        }
        const auto&               x = solution.parameters_;
        std::array<glm::dvec3, 2> points;
        for (unsigned i = 0; i < 2; ++i) {
            const auto p = OffsetPoint(i, {x[2 * i], x[2 * i + 1]}, *radius_ * signs_[i]);
            if (!p) {
                return {};
            }
            points[i] = *p;
        }
        return points;
    }

    /**
     * @brief Tries the fixed plane and, on nonconvergence, the adjusting plane.
     * @param seed Predicted UV pairs and projected spine seed.
     * @param low Lower parameter limits.
     * @param high Upper parameter limits.
     * @param plane Initial plane through the predicted station.
     * @param tolerance Partial solution acceptance bound.
     * @param observe Optional read-only trial observer for numerical verification.
     * @return Accepted or rejected final iterate, absent on invalid geometry.
     */
    template <class Observer = std::nullptr_t>
    [[nodiscard]] std::optional<VariableSolution> Solve(
        const VariableSystem::Row& seed,
        const VariableSystem::Row& low,
        const VariableSystem::Row& high,
        glm::dvec4                 plane,
        double                     tolerance,
        Observer                   observe = nullptr) {
        return IntersectVariableStep(
            seed,
            low,
            high,
            plane,
            tolerance,
            [&](const auto& parameters, glm::dvec4& current, bool retry) {
                auto system = Evaluate(parameters, current, retry);
                if constexpr (!std::is_same_v<Observer, std::nullptr_t>) {
                    if (system) {
                        observe(parameters, std::as_const(current), retry, std::as_const(*system));
                    }
                }
                return system;
            });
    }
};

}

#endif
