/**
 * @file variable-roll.h
 * @brief Builds the five exact cubic profiles from planar fillet rail ends.
 * @details Adapted from SmFilletSolver::CalcFilletGeom. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_ROLL_H
#define TS_SOLID_BLEND_VARIABLE_ROLL_H

#include "variable-order.h"
#include "variable-profiles.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Local data of a straight unsplit edge between two regular end stations.
 */
struct VariableRoll {
    const Curve&                   edge_;
    VariableTrim                   trim_;
    std::array<VariableRailEnd, 4> ends_;
    double                         extension_, tolerance_, angle_;
    bool                           before_, after_;
};

/**
 * @brief Solves an open linear fillet from the original edge and its first UV trim.
 * @details A third unique station needs the separate long-chain endpoint pruning rules.
 * Unsupported cases and failed continuations cannot publish a partial profile set.
 * @param chain Mutable private solver state, never shared with the input body.
 * @param roll Unordered contacts and original trace settings.
 * @return Centerline, UV curves and lifted rails, or no value on failure or cancellation.
 */
[[nodiscard]] inline std::optional<VariableProfiles> SolveVariableRoll(
    VariableIntersection& chain,
    const VariableRoll&   roll) {
    if (WorkScope::Cancelled() || !(roll.extension_ >= 0.) || !std::isfinite(roll.extension_)) {
        return {};
    }
    const auto range  = roll.trim_.spline_;
    const auto domain = roll.edge_.Space().Range();
    if (range.x < domain.x || range.y > domain.y) {
        return {};
    }
    const auto jet = VariableSpineJet(roll.edge_, range.x);
    if (!jet || !(glm::dot((*jet)[1], (*jet)[1]) >= 1.e-24)) {
        return {};
    }
    std::array<VariableConstraint, 4> contacts;
    if (OrderVariableEnds(roll.trim_, 0, roll.ends_, contacts) != 2) {
        return {};
    }
    const auto march  = VariablePlaneDomains(chain.charts_, roll.extension_, roll.tolerance_);
    const auto launch = PrepareVariableLaunch(
        chain,
        march,
        std::span(contacts).first(2),
        (*jet)[1],
        roll.tolerance_,
        roll.angle_,
        roll.before_,
        roll.after_);
    if (!launch) {
        return {};
    }
    std::vector<VariableCursor> route;
    const auto                  finish =
        TraceVariableRoute(chain, launch->seed_, launch->Path(), launch->extendBefore_, route);
    if (finish != VariableFinish::END && finish != VariableFinish::BOUNDARY &&
        finish != VariableFinish::EXHAUSTED && finish != VariableFinish::EXTENSION) {
        return {};
    }
    if (!BalanceVariableRoute(chain, route, launch->seed_.direction_)) {
        return {};
    }
    return MakeVariableProfiles(chain.charts_, route);
}

}

#endif
