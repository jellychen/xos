/**
 * @file setback-round.cc
 * @brief Validates a held setback request before constructing the stopped fillets.
 * @details C++20 implementation of SolidCraft fillet_setback. See solid/NOTICE.
 */

#include "held-kernel.h"

#include "solid/blend/setback-box.h"
#include "solid/blend/setback.h"
#include "solid/runtime/work-scope.h"
#include "solid/topo/axis-box.h"
#include "solid/topo/edge-pick.h"

#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {

/**
 * @brief Finds the vertex associated with the requested setback and checks every edge pick.
 * @param body Verified rectangular stock.
 * @param picks Three positions.
 * @param point Requested corner.
 * @param reach Pick tolerance in world units.
 * @return Common endpoint of three different edges, if it matches the corner pick.
 */
std::optional<glm::dvec3>
Junction(const Body& body, std::span<const glm::dvec3> picks, glm::dvec3 point, double reach) {
    const auto& shell    = body.Shell();
    double      distance = reach;
    std::size_t vertex   = shell.vertices_.size();
    for (std::size_t i = 0; i < shell.vertices_.size(); ++i) {
        const auto gap = glm::distance(shell.vertices_[i], point);
        if (gap <= distance) {
            distance = gap;
            vertex   = i;
        }
    }
    if (vertex == shell.vertices_.size()) {
        return {};
    }
    unsigned seen = 0;
    for (const auto p : picks) {
        const auto hit = NearestEdge(body, p);
        if (!hit || hit->distance_ > reach || (seen & (1u << hit->edge_))) {
            return {};
        }
        const auto edge = shell.edges_[hit->edge_];
        if (shell.uses_[edge.x].vertex_ != vertex && shell.uses_[edge.y].vertex_ != vertex) {
            return {};
        }
        seen |= 1u << hit->edge_;
    }
    return shell.vertices_[vertex];
}
}

/**
 * @brief Publishes only a checked, completed corner and leaves the held source unchanged.
 * @param body Source stock.
 * @param picks Distinct incident edge picks.
 * @param radius Constant section radius.
 * @param setbacks Vertex and travel distance, or empty for ordinary filleting.
 * @return Held result or no value for an invalid request or cancelled operation.
 */
std::optional<HeldBody> HeldKernel::FilletSetback(
    const HeldBody&                                body,
    std::span<const glm::dvec3>                    picks,
    double                                         radius,
    std::span<const std::pair<glm::dvec3, double>> setbacks) {
    if (setbacks.empty()) {
        return Fillet(body, picks, radius);
    }
    if (setbacks.size() != 1 || picks.size() != 3 || !(radius > 1.e-6 && radius < 1.e6) ||
        WorkScope::Cancelled()) {
        return {};
    }
    const auto [corner, travel] = setbacks.front();
    const auto& stock           = body.Native();
    const auto  bounds          = stock.Bounds();
    if (!bounds || !Detail::IsAxisBox(stock.Shell(), *bounds) || !(travel >= 0. && travel < 1.e6)) {
        return {};
    }
    const auto reach  = .05 * glm::length(bounds->second - bounds->first) + .001;
    const auto vertex = Junction(stock, picks, corner, reach);
    if (!vertex) {
        return {};
    }
    if (!travel) {
        return Fillet(body, picks, radius);
    }
    if (travel <= radius + 1.e-6) {
        return {};
    }
    const auto diagonal = (bounds->first - *vertex) + (bounds->second - *vertex);
    auto       result   = Hold(Detail::SetbackBox(*vertex, diagonal, radius, travel));
    if (WorkScope::Cancelled()) {
        return {};
    }
    return result;
}

/**
 * @brief Uses the same inspected construction for the value-based modelling interface.
 * @param body Immutable original solid.
 * @param picks Edge selection points.
 * @param radius Rolling radius.
 * @param setbacks Optional junction distance.
 * @return Native snapshot without retaining the temporary selection context.
 */
Body FilletSetback(
    const Body&                                    body,
    std::span<const glm::dvec3>                    picks,
    double                                         radius,
    std::span<const std::pair<glm::dvec3, double>> setbacks) {
    if (WorkScope::Cancelled()) {
        return {};
    }
    const auto source = HeldKernel::Hold(body);
    if (!source) {
        return {};
    }
    const auto result = HeldKernel::FilletSetback(*source, picks, radius, setbacks);
    return result ? result->Native() : Body{};
}

}
