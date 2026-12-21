/**
 * @file tangent-edge.cc
 * @brief Checks oriented edge sectors at the SMLib sample parameters.
 * @details Adapted from USD BRep SmEdge and SmEdgeuse. See solid/NOTICE.
 */

#include "body-query.h"
#include "face-index.h"

#include "solid/datum/points.h"

#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Checks opposite binormals and both normal projections along the edge.
 * @param edge Native manifold edge number.
 * @param angle Maximum angle in radians.
 * @return True if all samples pass, absent for invalid input or failed evaluation.
 */
std::optional<bool> BodyQuery::TangentEdge(std::size_t edge, double angle) const {
    const auto range = EdgeInterval(edge);
    if (!range || !(angle > 0. && angle < std::numbers::pi / 2.)) {
        return {};
    }

    const auto   faces   = *index_->body_.EdgeFaces(edge);
    const double degrees = angle * 180. / std::numbers::pi;
    const double limit   = std::cos((90. - degrees) * std::numbers::pi / 180.);
    for (double fraction : {.34, .78, .55, .12, .93}) {
        const auto sample = EdgeAt(edge, range->x + fraction * (range->y - range->x));
        if (!sample) {
            return {};
        }
        const auto normal = [&](unsigned f) -> std::optional<glm::dvec3> {
            if (index_->Plane(f)) {
                return index_->normals_[f];
            }
            return OutwardNormal(f, sample->first, ZoneTolerance());
        };
        const auto a = normal(faces.x), b = normal(faces.y);
        if (!a || !b) {
            return {};
        }
        const auto u = UnitDirection(glm::cross(*a, sample->second));
        const auto v = UnitDirection(glm::cross(*b, -sample->second));
        if (!u || !v) {
            return {};
        }
        if (glm::dot(*u, *v) > 0. || std::abs(glm::dot(*v, *a)) > limit ||
            std::abs(glm::dot(*u, *b)) > limit) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Returns results in caller order without changing the snapshot.
 * @param edges Edge numbers.
 * @param angle Maximum angle in radians.
 * @return Batch, absent for a bad angle, index or body.
 */
std::optional<std::vector<std::optional<bool>>> BodyQuery::EdgesWithin(
    std::span<const std::size_t> edges,
    double                       angle) const {
    if (!index_ || !(angle > 0. && angle < std::numbers::pi / 2.)) {
        return {};
    }
    std::vector<std::optional<bool>> results;
    results.reserve(edges.size());
    for (auto e : edges) {
        if (e >= index_->body_.Shell().edges_.size()) {
            return {};
        }
        results.push_back(TangentEdge(e, angle));
    }
    return results;
}

}
