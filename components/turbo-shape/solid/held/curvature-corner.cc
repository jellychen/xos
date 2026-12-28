/**
 * @file curvature-corner.cc
 * @brief Resolves three-way corners before constructing stopped circular or quintic rolls.
 * @details C++20 adaptation of NVIDIA SMLib and SolidCore blend geometry. See solid/NOTICE.
 */

#include "held-kernel.h"

#include "solid/blend/setback-box.h"
#include "solid/runtime/work-scope.h"
#include "solid/topo/axis-box.h"
#include "solid/topo/edge-pick.h"

#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {

/**
 * @brief Identifies corners where every incident edge was explicitly selected.
 * @param body Immutable source.
 * @param picks Model-space selections.
 * @param reach Maximum allowed distance to an edge.
 * @return All complete junctions, or no value for a miss or partially selected higher valence.
 */
std::optional<std::vector<unsigned>>
Corners(const Body& body, std::span<const glm::dvec3> picks, double reach) {
    const auto&                shell = body.Shell();
    std::vector<unsigned char> seen(shell.edges_.size());
    std::vector<unsigned>      selected(shell.vertices_.size());
    for (const auto point : picks) {
        if (WorkScope::Cancelled()) {
            return {};
        }
        const auto hit = NearestEdge(body, point);
        if (!hit || !(hit->distance_ <= reach) || seen[hit->edge_]) {
            return {};
        }
        const auto ends = body.EdgeVertices(hit->edge_);
        if (!ends) {
            return {};
        }
        seen[hit->edge_] = 1;
        ++selected[ends->x];
        if (ends->x != ends->y) {
            ++selected[ends->y];
        }
    }

    std::vector<unsigned> corners;
    for (unsigned i = 0; i < selected.size(); ++i) {
        if (selected[i] >= 3) {
            corners.push_back(i);
        }
    }
    if (!corners.empty()) {
        for (std::size_t i = 0; i < seen.size(); ++i) {
            if (!seen[i]) {
                const auto ends = body.EdgeVertices(i);
                if (!ends || selected[ends->x] >= 3 || selected[ends->y] >= 3) {
                    return {};
                }
            }
        }
    }
    return corners;
}
}

/**
 * @brief Applies the native six-patch closure at the selected corner of a box.
 * @param body Original immutable solid.
 * @param picks Model-space points near distinct physical edges.
 * @param radius Rolling radius for the contact rails.
 * @param setbacks Vertex and travel pairs in input order.
 * @param curvature Select quintic sections along all three rolls.
 * @return An inspected solid or no value when any selection, trim or geometry check fails.
 */
std::optional<HeldBody> HeldKernel::FilletG2Corners(
    const HeldBody&                                body,
    std::span<const glm::dvec3>                    picks,
    double                                         radius,
    std::span<const std::pair<glm::dvec3, double>> setbacks,
    bool                                           curvature) {
    const auto& source = body.Native();
    if (!source || picks.empty() || picks.size() > source.Shell().edges_.size() ||
        !(radius > 1.e-6 && radius < 1.e6) || WorkScope::Cancelled()) {
        return {};
    }
    const auto bounds = source.Bounds();
    if (!bounds) {
        return {};
    }
    const double reach   = .05 * glm::length(bounds->second - bounds->first) + 1.e-3;
    const auto   corners = Corners(source, picks, reach);
    if (!corners) {
        return {};
    }
    if (corners->empty()) {
        return curvature ? FilletG2(body, picks, radius) : Fillet(body, picks, radius);
    }
    if (corners->size() != 1 || picks.size() != 3 || !Detail::IsAxisBox(source.Shell(), *bounds)) {
        return {};
    }

    const auto corner   = source.Shell().vertices_[corners->front()];
    double     distance = 1.5 * radius;
    for (const auto& [point, travel] : setbacks) {
        if (!(glm::distance(point, corner) <= reach)) {
            return {};
        }
        distance = travel;
    }
    if (!(distance > radius + 1.e-6 && distance < 1.e6)) {
        return {};
    }
    const auto diagonal = (bounds->first - corner) + (bounds->second - corner);
    auto       result   = Hold(Detail::SetbackBox(corner, diagonal, radius, distance, curvature));
    if (WorkScope::Cancelled()) {
        return {};
    }
    return result;
}

}
