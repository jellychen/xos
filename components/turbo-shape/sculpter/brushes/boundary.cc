/**
 * @file boundary.cc
 * @brief Transfer boundary motion along visible surface edges inside the tip.
 */
#include "operations.h"

#include <algorithm>
#include <limits>
#include <queue>
#include <cmath>
#include <unordered_map>

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Compute bounded geodesic distance from eligible rim vertices.
 * @param source Immutable connected fans for this stamp.
 * @param footprint Working vertices. Fully masked points are not in the graph.
 */
void PropagateBoundary(const SculptMesh& source, Footprint& footprint) {
    using Entry         = std::pair<double, size_t>;
    auto&        hits   = footprint.hits_;
    const double radius = footprint.brush_.radius_;

    /*
     * Index only the local patch. Disconnected islands, protected rims and
     * fully masked barriers must not inherit motion through empty space.
     */
    std::unordered_map<Surface::IndexType, size_t> slots;
    slots.reserve(hits.size());
    std::vector<size_t> rim(hits.size());
    std::vector<double> distance(hits.size(), std::numeric_limits<double>::infinity());
    std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> pending;
    for (size_t i = 0; i < hits.size(); ++i) {
        const auto v = hits[i].vertex_;
        slots.emplace(v.Index(), i);
        if (source.rings_->IsBoundary(v)) {
            rim[i]      = i;
            distance[i] = 0;
            pending.emplace(0, i);
        }
    }
    while (!pending.empty()) {
        const auto [cost, i] = pending.top();
        pending.pop();
        if (cost != distance[i]) {
            continue;
        }
        for (const auto v : source.Vertices(hits[i].vertex_)) {
            const auto next = slots.find(v.Index());
            if (next == slots.end()) {
                continue;
            }
            const size_t j = next->second;
            const double d = cost + glm::distance(hits[i].point_, hits[j].point_);
            if (d < radius && d < distance[j]) {
                rim[j]      = rim[i];
                distance[j] = d;
                pending.emplace(d, j);
            }
        }
    }
    for (size_t i = 0; i < hits.size(); ++i) {
        const double t   = std::max(0., 1.0 - distance[i] / radius);
        auto&        hit = hits[i];
        if (t <= 0.) {
            hit.delta_ = glm::dvec3(0.);
            continue;
        }
        if (footprint.brush_.tool_ == Tool::BOUNDARY) {
            /*
             * Bend about the tangent of the nearest open rim. Parallel
             * motion slides the cursor along the rim without stretching it.
             */
            hit.delta_       = glm::dvec3(0.);
            const auto& root = hits[rim[i]];
            const auto  h    = source.rings_->Fan(root.vertex_);
            if (h.size() < 2 || h.front().first.IsValid()) {
                continue;
            }
            const auto chord = Position(source, source.rings_->ToVertex(h[0])) -
                               Position(source, source.rings_->ToVertex(h[1]));
            if (glm::length(chord) <= 1.e-12 * radius) {
                continue;
            }
            const auto axis   = glm::normalize(chord);
            const auto inward = glm::cross(axis, root.normal_);
            const auto arm    = hit.point_ - root.point_ - inward * radius;
            for (size_t j = 0; j < footprint.count_; ++j) {
                if (!hit.weights_[j]) {
                    continue;
                }
                const auto   drag   = footprint.signs_[j] * footprint.sample_.drag_;
                const double travel = glm::dot(drag, inward) + glm::dot(drag, root.normal_);
                const double angle  = std::atan2(travel, radius) * footprint.brush_.strength_ *
                                     footprint.sample_.pressure_ * hit.weights_[j] * hit.freedom_;
                const auto radial = arm - axis * glm::dot(axis, arm);
                hit.delta_ +=
                    ((std::cos(angle) - 1.) * radial + std::sin(angle) * glm::cross(axis, radial)) *
                    (hit.peak_ / hit.sum_);
            }
        }
        hit.delta_ *= t * t * (3.0 - 2.0 * t);
    }
}

}
