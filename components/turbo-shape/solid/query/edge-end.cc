/**
 * @file edge-end.cc
 * @brief Resolves competing faces at extrusion end picks.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "edge-end.h"

#include "body-query.h"
#include "face-index.h"

#include "solid/datum/points.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {

/**
 * @brief Tests a unit sweep against a plane or a cylinder generator.
 * @param index Snapshot support data.
 * @param face Native face number.
 * @param direction Unit sweep vector.
 * @return True for a surface along which the sweep runs.
 */
bool RunsAlong(const Detail::FaceIndex& index, unsigned face, glm::dvec3 direction) {
    if (index.Plane(face)) {
        return std::abs(glm::dot(index.normals_[face], direction)) < 1.e-6;
    }
    const auto* axis = index.body_.Shell().geometry_->surfaces_[face].CylinderSupport();
    return axis && glm::length(glm::cross(axis->z_, direction)) < 1.e-6;
}

}

/**
 * @brief Gathers equally near edges, then tests all incident end faces for smoothness.
 * @param point World pick.
 * @param direction Extrusion direction.
 * @param tolerance Maximum pick distance.
 * @param recordTolerance Tolerance used to identify the same location.
 * @return Extrusion decision or no value for invalid or unsupported input.
 */
std::optional<EdgeEnd> BodyQuery::PickEdgeEnd(
    glm::dvec3                   point,
    glm::dvec3                   direction,
    double                       tolerance,
    double                       recordTolerance,
    std::span<const std::size_t> recordOrder) const {
    const auto unit = UnitDirection(direction);
    if (!index_ || !Detail::Finite(point) || !unit || !(tolerance > 0. && tolerance < 1.e6) ||
        recordTolerance < 0. || !std::isfinite(recordTolerance)) {
        return {};
    }
    const auto count = index_->body_.Shell().edges_.size();
    if (!recordOrder.empty()) {
        if (recordOrder.size() != count) {
            return {};
        }
        std::vector<bool> seen(count);
        for (auto edge : recordOrder) {
            if (edge >= count || seen[edge]) {
                return {};
            }
            seen[edge] = true;
        }
    }
    const auto diagonal = index_->Diagonal();
    if (!diagonal) {
        return {};
    }
    const double slack = std::max(recordTolerance, 1.e-9) + 1.e-7 * *diagonal;
    if (!std::isfinite(slack)) {
        return {};
    }

    const auto&                                 body = index_->body_;
    std::vector<std::pair<std::size_t, double>> distances;
    double                                      best    = std::numeric_limits<double>::infinity();
    std::size_t                                 nearest = 0;
    // A competing edge is checked against the faces collected up to that point.
    for (std::size_t i = 0; i < count; ++i) {
        const auto e     = recordOrder.empty() ? i : recordOrder[i];
        const auto faces = *body.EdgeFaces(e);
        // Split half turns represent the two sides of one periodic wall.
        if (faces.x == faces.y ||
            (index_->round_ && !index_->PeriodicRound() && std::min(faces.x, faces.y) >= 2)) {
            continue;
        }
        const auto distance = EdgeDistance(e, point);
        if (!distance || !std::isfinite(*distance)) {
            continue;
        }
        if (*distance < best) {
            best    = *distance;
            nearest = e;
        }
        // Only distances within either final comparison band can affect the decision.
        const double bound = std::min(best, tolerance);
        if (*distance <= bound + slack || *distance < 4. * bound) {
            distances.emplace_back(e, *distance);
        }
    }
    if (best > tolerance) {
        return EdgeEnd{};
    }

    std::vector<unsigned> at;
    const auto            contains = [](const auto& ids, unsigned id) {
        return std::find(ids.begin(), ids.end(), id) != ids.end();
    };
    const auto append = [&](glm::uvec2 faces) {
        for (auto f : {faces.x, faces.y}) {
            if (!contains(at, f)) {
                at.push_back(f);
            }
        }
    };
    append(*body.EdgeFaces(nearest));
    for (const auto& [edge, distance] : distances) {
        const auto faces = *body.EdgeFaces(edge);
        if (distance <= best + slack) {
            append(faces);
        } else if (distance < 4. * best && (!contains(at, faces.x) || !contains(at, faces.y))) {
            return EdgeEnd{};
        }
    }

    const auto d = glm::normalize(*unit);
    for (auto f : at) {
        if (!index_->Exact(f)) {
            return {};
        }
    }
    std::erase_if(at, [&](auto f) { return RunsAlong(*index_, f, d); });
    if (at.size() == 1) {
        return EdgeEnd{EdgeEndKind::FACE, at.front()};
    }
    if (at.empty()) {
        return EdgeEnd{};
    }

    constexpr double      angle = .5 * std::numbers::pi / 180.;
    const EdgeEnd         both{EdgeEndKind::BOTH, {}};
    std::vector<unsigned> joined;
    for (const auto& [edge, distance] : distances) {
        if (distance > best + slack) {
            continue;
        }
        const auto faces = *body.EdgeFaces(edge);
        if (contains(at, faces.x) && contains(at, faces.y)) {
            const auto smooth = TangentEdge(edge, angle);
            if (!smooth) {
                return {};
            }
            if (!*smooth) {
                return both;
            }
            joined.push_back(faces.x);
            joined.push_back(faces.y);
        }
    }
    for (auto f : at) {
        if (!contains(joined, f)) {
            return both;
        }
    }
    return EdgeEnd{};
}

}
