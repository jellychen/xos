/**
 * @file variable-walk.h
 * @brief Traces an open regular planar fillet from an oriented starting station.
 * @details Adapted from SmSurfaceIntersector::TraceCurve and TestPoint. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_WALK_H
#define TS_SOLID_BLEND_VARIABLE_WALK_H

#include "variable-stop.h"
#include "variable-stride.h"
#include "solid/runtime/work-scope.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Ordered constraints for an open trace without competing start curves.
 */
struct VariablePath {
    std::span<const VariableMarker> through_{};
    const VariableMarker*           end_{};
    std::optional<double>           extension_{};
    double                          lastThrough_ = 0.;
    bool                            atFirst_     = true;
};

/**
 * @brief Terminal state of a single trace direction.
 */
enum class VariableFinish {
    END,
    BOUNDARY,
    EXTENSION,
    EXHAUSTED,
    REJECTED,
    FAILED,
    LIMIT,
    CANCELLED
};

/**
 * @brief Streams the committed stations of a single directed trace into caller scratch storage.
 * @details The caller owns the previous stations and must discard the entire candidate on
 * rejection, limit, failure or cancellation. No rejected restoration may enter the station list.
 * @param chain Shared local geometry with mutable spline extensions.
 * @param search Starting station, orientation, tolerances and search history.
 * @param path Targets in travel order and optional extension distance.
 * @param emit Receives each new station after selection, excluding the supplied start.
 * @return Terminal event or a reason to discard the candidate.
 */
template <class Emit>
[[nodiscard]] VariableFinish ContinueVariablePath(
    VariableIntersection& chain,
    VariableStride&       search,
    VariablePath&         path,
    Emit&&                emit) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    if (search.phase_ != VariableSearch::INITIAL || !(search.tolerance_ > 0.) ||
        (path.extension_ && !std::isfinite(*path.extension_))) {
        return VariableFinish::FAILED;
    }
    unsigned count = 0;
    while (count < 5000) {
        if (WorkScope::Cancelled()) {
            return VariableFinish::CANCELLED;
        }
        const auto phase = search.phase_;
        auto       start = search.current_;
        if (phase == VariableSearch::INITIAL && std::abs(start.march_.step_) <= 1.e-12) {
            start.march_.step_ = 100. * search.tolerance_;
        }
        const auto trial = search.Trial(chain);
        if (!trial) {
            return VariableFinish::FAILED;
        }
        if (!trial->accepted_) {
            if (phase == VariableSearch::RESTORE) {
                return VariableFinish::REJECTED;
            }
            if (search.phase_ == VariableSearch::STOP) {
                return VariableFinish::EXHAUSTED;
            }
            continue;
        }
        if (search.phase_ == VariableSearch::RESTORE) {
            continue;
        }
        auto       candidate = trial->next_;
        const bool early     = phase == VariableSearch::INITIAL || phase == VariableSearch::SHRINK;
        const auto test      = [&](bool through) -> std::optional<VariableEvent> {
            VariableLimits limits{};
            if (!path.through_.empty()) {
                limits.through_ = &path.through_.front();
            }
            limits.end_     = path.end_;
            limits.atFirst_ = path.atFirst_;
            if (path.extension_ && path.lastThrough_ != 0.) {
                limits.extensionEnd_ = path.lastThrough_ + *path.extension_;
            }
            const auto decision = TestVariablePoint(start, candidate, limits, search.tolerance_);
            if (!decision) {
                return {};
            }
            if (const auto* point = decision->marker_) {
                const bool interior = decision->event_ == VariableEvent::THROUGH;
                if (!search.Snap(
                        chain, start, candidate, point->uv_, point->spine_, through && interior)) {
                    return {};
                }
                candidate = search.current_;
                if (interior) {
                    path.through_ = path.through_.subspan(1);
                    if (path.through_.empty()) {
                        path.lastThrough_ = candidate.parameter_;
                    }
                }
            }
            return decision->event_;
        };
        auto event = VariableEvent::CONTINUE;
        if (phase != VariableSearch::RESTORE) {
            const auto first = test(early);
            if (!first) {
                return VariableFinish::FAILED;
            }
            event = *first;
            if (event == VariableEvent::CONTINUE && search.phase_ == VariableSearch::GROW) {
                continue;
            }
        }
        if (event == VariableEvent::CONTINUE || (event == VariableEvent::THROUGH && !early)) {
            if (search.phase_ == VariableSearch::STOP) {
                return VariableFinish::EXHAUSTED;
            }
            const auto last = test(false);
            if (!last) {
                return VariableFinish::FAILED;
            }
            event = *last;
        }
        if (!(candidate.parameter_ > start.parameter_)) {
            return VariableFinish::FAILED;
        }
        emit(std::as_const(candidate));
        path.atFirst_ = false;
        /* A through point substituted before growth restarts TraceCurve before
         * the ordinary point counter is incremented. */
        if (!(early && event == VariableEvent::THROUGH)) {
            ++count;
        }
        if (event == VariableEvent::END) {
            return VariableFinish::END;
        }
        if (event == VariableEvent::BOUNDARY) {
            return VariableFinish::BOUNDARY;
        }
        if (event == VariableEvent::EXTENSION) {
            return VariableFinish::EXTENSION;
        }
    }
    return VariableFinish::LIMIT;
}

/**
 * @brief Starts an isolated direction without consuming the caller's marker list.
 * @param chain Mutable trial geometry.
 * @param search Directed search state.
 * @param path Ordered tracing constraints.
 * @param emit Callback for accepted stations.
 * @return Reason for termination.
 */
template <class Emit>
[[nodiscard]] VariableFinish WalkVariablePath(
    VariableIntersection& chain,
    VariableStride&       search,
    VariablePath          path,
    Emit&&                emit) {
    return ContinueVariablePath(chain, search, path, emit);
}

}

#endif
