/**
 * @file variable-stop.h
 * @brief Selects prescribed points and trace termination on planar fillet rails.
 * @details Adapted from SmSurfaceIntersector::TestPoint. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_STOP_H
#define TS_SOLID_BLEND_VARIABLE_STOP_H

#include "variable-marker.h"

#include <ranges>
#include <span>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Start candidate with its boundary classification from the originating solver.
 */
struct VariableStart {
    VariableMarker point_;
    bool           tangentBoundary_;
};

/**
 * @brief Borrowed active markers and curve history before accepting a step.
 */
struct VariableLimits {
    const VariableMarker*          through_{};
    std::span<const VariableStart> starts_{};
    const VariableMarker*          first_{};
    const VariableMarker*          end_{};
    bool                           atFirst_{}, atStart_{}, canClose_{};
    std::optional<double>          extensionEnd_{};
};

/**
 * @brief First applicable stop condition in native evaluation order.
 */
enum class VariableEvent {
    CONTINUE,
    THROUGH,
    START,
    CLOSE,
    END,
    EXTENSION,
    BOUNDARY
};

/**
 * @brief Optional prescribed replacement and the resulting termination state.
 */
struct VariableDecision {
    VariableEvent         event_;
    const VariableMarker* marker_;
    bool                  done_;
};

/**
 * @brief Tests each rail against both sides of its support domain.
 * @param rail Candidate UV and direction in its bounded chart.
 * @return True if the rail meets a boundary with significant transverse velocity.
 */
[[nodiscard]] inline bool VariableAtBoundary(const VariableRail& rail) noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    const auto   size     = glm::max(glm::abs(rail.low_), glm::abs(rail.high_));
    const double scale    = 1. + std::max(size.x, size.y);
    const double distance = 1.e-12 * scale * 100., velocity = 1.e-6 * scale * 10.;
    for (int j = 0; j < 2; ++j) {
        if ((std::abs(rail.point_[j] - rail.low_[j]) <= distance ||
             std::abs(rail.point_[j] - rail.high_[j]) <= distance) &&
            std::abs(rail.rate_[j]) > velocity) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Determines the next event without modifying the marker lists or the trace.
 * @param from Previous station.
 * @param to Proposed endpoint.
 * @param limits Remaining targets and first-station state, borrowed until the decision is used.
 * @param tolerance Spatial approximation tolerance.
 * @param observe Optional per-marker numerical observer.
 * @return Event and borrowed replacement, absent for invalid input or failed evaluation.
 */
template <class Observer = std::nullptr_t>
[[nodiscard]] inline std::optional<VariableDecision> TestVariablePoint(
    const VariableCursor& from,
    const VariableCursor& to,
    const VariableLimits& limits,
    double                tolerance,
    Observer              observe = nullptr) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    if (!(tolerance > 0.) || !std::isfinite(tolerance) || !std::isfinite(to.parameter_)) {
        return {};
    }
    const auto match = [&](const VariableMarker& point) {
        const auto test = MatchVariableMarker(from, to, point, tolerance);
        if constexpr (!std::is_same_v<Observer, std::nullptr_t>) {
            if (test) {
                observe(point, *test);
            }
        }
        return test;
    };
    if (limits.through_) {
        const auto result = match(*limits.through_);
        if (!result) {
            return {};
        }
        if (result->Reached()) {
            return VariableDecision{VariableEvent::THROUGH, limits.through_, false};
        }
    }
    if (!limits.atStart_) {
        for (const auto& start : std::views::reverse(limits.starts_)) {
            const auto& point = start.point_;
            if (glm::distance(from.march_.center_, point.center_) < tolerance) {
                const auto nearby = [&](unsigned i) {
                    const auto& rail = from.march_.rails_[i];
                    return glm::distance(rail.point_, point.uv_[i]) <
                           glm::length(rail.high_ - rail.low_) / 2.;
                };
                if (nearby(0) && nearby(1)) {
                    continue;
                }
            }
            const auto result = match(point);
            if (!result) {
                return {};
            }
            if (result->Reached()) {
                return VariableDecision{VariableEvent::START, &point, !start.tangentBoundary_};
            }
        }
    }
    if (limits.first_ && limits.canClose_) {
        const auto result = match(*limits.first_);
        if (!result) {
            return {};
        }
        if (result->Reached()) {
            return VariableDecision{VariableEvent::CLOSE, limits.first_, true};
        }
    }
    if (limits.end_) {
        const auto result = match(*limits.end_);
        if (!result) {
            return {};
        }
        if (result->Reached() &&
            !(limits.atFirst_ &&
              glm::distance(from.march_.center_, limits.end_->center_) < tolerance)) {
            return VariableDecision{VariableEvent::END, limits.end_, true};
        }
    } else if (limits.extensionEnd_ && to.parameter_ > *limits.extensionEnd_) {
        return VariableDecision{VariableEvent::EXTENSION, nullptr, true};
    }
    for (const auto& rail : to.march_.rails_) {
        if (VariableAtBoundary(rail)) {
            return VariableDecision{VariableEvent::BOUNDARY, nullptr, true};
        }
    }
    return VariableDecision{VariableEvent::CONTINUE, nullptr, false};
}

}

#endif
