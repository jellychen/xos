/**
 * @file edge-pick.cc
 * @brief Projects picks onto the original edge geometry without a display mesh.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "edge-pick.h"
#include "round-profile.h"
#include "solid/curve/closest.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Projects a point onto one complete bounded edge.
 * @param body Source snapshot.
 * @param edge Edge in the current boundary.
 * @param target Finite query in model coordinates.
 * @return Closest hit or no value on a missing edge or failed projection.
 */
std::optional<EdgePick> ClosestEdgePoint(const Body& body, std::size_t edge, glm::dvec3 target) {
    const auto endpoints = body.EdgeVertices(edge);
    if (!endpoints || !Detail::Finite(target)) {
        return {};
    }
    const auto& shell = body.Shell();
    if (shell.geometry_ && shell.geometry_->curves_[edge]) {
        const auto& curve = *shell.geometry_->curves_[edge];
        const auto  hit   = ClosestPoint(curve, target);
        if (!hit) {
            return {};
        }
        const auto bounds = curve.Space().Range();
        return EdgePick{
            edge,
            hit->point_,
            (hit->parameter_ - bounds.x) / (bounds.y - bounds.x),
            hit->distance_};
    }
    const auto   a = shell.vertices_[endpoints->x], d = shell.vertices_[endpoints->y] - a;
    const double t        = std::clamp(glm::dot(target - a, d) / glm::dot(d, d), 0., 1.);
    const auto   p        = a + t * d;
    const auto   distance = glm::distance(p, target);
    if (!std::isfinite(distance)) {
        return {};
    }
    return EdgePick{edge, p, t, distance};
}

/**
 * @brief Selects the nearest physical edge, excluding chart seams of native full turns.
 * @param body Source snapshot.
 * @param target Finite query in model coordinates.
 * @return Nearest hit in shell order or no value on a missing or unresolved boundary.
 */
std::optional<EdgePick> NearestEdge(const Body& body, glm::dvec3 target) {
    if (!body || !Detail::Finite(target)) {
        return {};
    }
    const bool              full = Detail::ReadRoundProfile(body).has_value();
    std::optional<EdgePick> result;
    const auto&             shell = body.Shell();
    for (std::size_t i = 0; i < shell.edges_.size(); ++i) {
        if (full || (shell.geometry_ && shell.geometry_->turn_)) {
            const auto faces = body.EdgeFaces(i);
            if (!faces || faces->x == faces->y || (full && std::min(faces->x, faces->y) >= 2)) {
                continue;
            }
        }
        const auto pick = ClosestEdgePoint(body, i, target);
        if (!pick) {
            return {};
        }
        if (!result || pick->distance_ < result->distance_) {
            result = pick;
        }
    }
    return result;
}

}
