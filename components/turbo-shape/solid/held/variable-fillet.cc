/**
 * @file variable-fillet.cc
 * @brief Resolves retained-body picks and publishes a checked variable round.
 * @details Adapted from SolidCraft variable fillets. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "held-kernel.h"

#include "solid/runtime/work-scope.h"
#include "solid/topo/edge-pick.h"

#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Routes an edge through the same checks as a one-edge chain.
 * @param body Input retained solid.
 * @param edgeAt Edge pick.
 * @param start Beginning of the law.
 * @param law Clamped profile.
 * @return Inspected solid on success.
 */
std::optional<HeldBody> HeldKernel::FilletVariable(
    const HeldBody&     body,
    glm::dvec3          edgeAt,
    glm::dvec3          start,
    const RadiusSpline& law) {
    return FilletVariableChain(body, {&edgeAt, 1}, start, law);
}

/**
 * @brief Resolves picks on the original stock and defers publication until all trims are verified.
 * @param body Immutable input.
 * @param edges Selections in pick order.
 * @param start Chooses the first endpoint.
 * @param law Radius law over the entire selected path.
 * @return Inspected solid or no value.
 */
std::optional<HeldBody> HeldKernel::FilletVariableChain(
    const HeldBody&             body,
    std::span<const glm::dvec3> edges,
    glm::dvec3                  start,
    const RadiusSpline&         law) {
    return FilletVariableChain(body, edges, start, law, VariableFit::ANALYTIC);
}

/**
 * @brief Keeps the chart explicit through pick resolution and shell validation.
 * @param body Immutable input.
 * @param edges Picks in arbitrary order.
 * @param start Chooses the first terminal.
 * @param law Shared radius law.
 * @param fit Requested construction mode.
 * @return Retained candidate, or no change on rejection or cancellation.
 */
std::optional<HeldBody> HeldKernel::FilletVariableChain(
    const HeldBody&             body,
    std::span<const glm::dvec3> edges,
    glm::dvec3                  start,
    const RadiusSpline&         law,
    VariableFit                 fit) {
    if (edges.empty() || !std::isfinite(glm::length(start)) || WorkScope::Cancelled()) {
        return {};
    }
    const auto& source = body.Native();
    const auto& shell  = source.Shell();
    const auto  bounds = source.Bounds();
    if (!bounds || edges.size() > shell.edges_.size()) {
        return {};
    }
    const auto            reach = .05 * glm::length(bounds->second - bounds->first) + 1.e-3;
    std::vector<unsigned> selected;
    std::vector<bool>     used(shell.edges_.size());
    selected.reserve(edges.size());
    for (const auto point : edges) {
        if (!std::isfinite(glm::length(point)) || WorkScope::Cancelled()) {
            return {};
        }
        const auto hit = NearestEdge(source, point);
        if (!hit || !(hit->distance_ <= reach)) {
            return {};
        }
        if (!used[hit->edge_]) {
            selected.push_back(static_cast<unsigned>(hit->edge_));
            used[hit->edge_] = true;
        }
    }
    auto candidate = Detail::VariableBlend(shell, selected, start, law, fit);
    if (!candidate || !(candidate.Volume() < source.Volume()) || WorkScope::Cancelled()) {
        return {};
    }
    return Hold(std::move(candidate));
}

}
