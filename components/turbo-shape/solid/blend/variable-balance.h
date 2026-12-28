/**
 * @file variable-balance.h
 * @brief Balances regular planar fillet stations before Hermite interpolation.
 * @details Adapted from SmFilletIntersector::FlushCurve. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_BALANCE_H
#define TS_SOLID_BLEND_VARIABLE_BALANCE_H

#include "variable-route.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Solves the sphere on the averaged normal plane, then recomputes both rail jets.
 * @param chain Shared offsets and extensions after tracing.
 * @param a First station of the span.
 * @param b Last station of the span.
 * @param direction Orientation of the assembled route.
 * @return A strictly interior station or no value for an invalid solve.
 */
[[nodiscard]] inline std::optional<VariableCursor> VariableMidpoint(
    VariableIntersection& chain,
    const VariableCursor& a,
    const VariableCursor& b,
    double                direction) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    if (!chain.radius_) {
        return {};
    }
    auto mid       = a;
    mid.parameter_ = .5 * a.parameter_ + .5 * b.parameter_;
    if (!(mid.parameter_ > a.parameter_ && mid.parameter_ < b.parameter_)) {
        return {};
    }
    const auto& first   = a.march_;
    const auto& last    = b.march_;
    auto&       march   = mid.march_;
    march.center_       = .5 * first.center_ + .5 * last.center_;
    auto         normal = .5 * first.tangent_ + .5 * last.tangent_;
    const double length = .5 * glm::length(first.tangent_) + .5 * glm::length(last.tangent_);
    const auto   unit   = [](glm::dvec3& vector) {
        const double squared = glm::dot(vector, vector);
        if (!(squared >= 1.e-24) || !std::isfinite(squared)) {
            return false;
        }
        if (std::abs(squared - 1.) > 1.e-24) {
            vector /= std::sqrt(squared);
        }
        return true;
    };
    if (!unit(normal)) {
        normal = {0., 0., 1.};
    }
    normal *= length;
    if (!unit(normal)) {
        return {};
    }
    march.tangent_ = normal;
    march.step_    = 0.;
    std::array<glm::dvec2, 2> guess;
    for (unsigned j = 0; j < 2; ++j) {
        guess[j] = .5 * first.rails_[j].point_ + .5 * last.rails_[j].point_;
    }
    const auto root = march.SolvePlane(chain, guess, *chain.radius_ * chain.signs_[0], nullptr);
    if (!root || !root->accepted_) {
        return {};
    }
    mid.spine_ = root->parameters_[4];
    for (unsigned j = 0; j < 2; ++j) {
        march.rails_[j].point_ = {root->parameters_[2 * j], root->parameters_[2 * j + 1]};
    }
    march.step_         = 1.e-5;
    const auto crossing = EvaluateVariableCrossing(chain, march, mid.spine_, direction);
    if (!crossing) {
        return {};
    }
    mid.angle_     = crossing->angle_;
    march.center_  = crossing->supports_[0].point_;
    march.tangent_ = crossing->tangent_;
    march.offset_  = *chain.radius_ * chain.signs_[0];
    for (unsigned j = 0; j < 2; ++j) {
        march.rails_[j].rate_ = crossing->rates_[j];
    }
    return mid;
}

/**
 * @brief Removes the short penultimate span endpoint and evens adjacent span ratios.
 * @param chain Per-route scratch, discarded on failure.
 * @param points Ordered route. Discard the candidate if balancing fails.
 * @param direction Forward orientation before any backward extension.
 * @param failedSpan Optional index of the span whose midpoint could not be solved.
 * @return True when the native pass termination condition has been reached.
 */
[[nodiscard]] inline bool BalanceVariableRoute(
    VariableIntersection&        chain,
    std::vector<VariableCursor>& points,
    double                       direction,
    std::size_t*                 failedSpan = nullptr) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    if (points.size() < 2 || std::abs(direction) != 1. ||
        !std::isfinite(points.front().parameter_)) {
        return false;
    }
    const auto span = [&](std::size_t i) {
        return points[i + 1].parameter_ - points[i].parameter_;
    };
    for (std::size_t i = 0; i + 1 < points.size(); ++i) {
        if (!(span(i) > 0.) || !std::isfinite(span(i))) {
            return false;
        }
    }
    const auto n = points.size();
    if (n > 2 && span(n - 3) / span(n - 2) > 10.) {
        points.erase(points.end() - 2);
    }
    const auto limit = 3 * points.size();
    while (points.size() <= limit) {
        const auto before = points.size();
        for (std::size_t j = 0; j + 1 < points.size(); ++j) {
            if (WorkScope::Cancelled()) {
                return false;
            }
            const double width = span(j);
            if ((j > 0 && width / span(j - 1) > 2.8) ||
                (j + 2 < points.size() && width / span(j + 1) > 2.8)) {
                const auto mid = VariableMidpoint(chain, points[j], points[j + 1], direction);
                if (!mid) {
                    if (failedSpan) {
                        *failedSpan = j;
                    }
                    return false;
                }
                points.insert(points.begin() + j + 1, *mid);
                ++j;
            }
        }
        if (before == points.size()) {
            break;
        }
    }
    return true;
}

}

#endif
