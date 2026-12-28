/**
 * @file planar-seam.h
 * @brief Certifies exact spline partitions of convex planar faces.
 */

#ifndef TS_SOLID_TOPO_PLANAR_SEAM_H
#define TS_SOLID_TOPO_PLANAR_SEAM_H

#include "patch-shell.h"

#include <algorithm>
#include <numeric>
#include <vector>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Proves that two co-oriented faces meet along a simple interior arc only.
 * @param shell Closed incidence with curves already bound to both supporting planes.
 * @param edge Candidate shared spline in increasing parameter order.
 * @param epsilon Model-space separation threshold.
 * @param work Remaining control-hull comparison budget.
 * @param refined Tighter homogeneous hull if the original polygon crosses the perimeter.
 * @return True for a monotone spline strictly inside a convex straight perimeter.
 */
[[nodiscard]] inline bool PlanarPartition(
    const Boundary&          shell,
    unsigned                 edge,
    double                   epsilon,
    std::size_t&             work,
    std::vector<glm::dvec4>& refined) {
    const auto& g     = *shell.geometry_;
    const auto  pair  = shell.edges_[edge];
    const auto& first = shell.uses_[pair.x];
    const auto& last  = shell.uses_[pair.y];
    const auto& a     = shell.faces_[shell.loops_[first.loop_].face_];
    const auto& b     = shell.faces_[shell.loops_[last.loop_].face_];
    if (a.size_ != 1 || b.size_ != 1 || &a == &b) {
        return false;
    }
    const auto normal = glm::cross(a.plane_.du_, a.plane_.dv_);
    if (glm::distance(normal, glm::cross(b.plane_.du_, b.plane_.dv_)) > 1.e-11) {
        return false;
    }
    const auto& curve    = *g.curves_[edge];
    const auto  controls = curve.Controls();
    const auto  knots    = curve.Space().Knots();
    const auto  degree   = curve.Space().Degree();
    for (std::size_t i = degree + 1; i < controls.size(); ++i) {
        if (i + degree < controls.size() && knots[i] == knots[i + degree]) {
            return false;
        }
    }

    /* Positive weights and ordered projection make the rational curve one-to-one. */
    const auto   start  = shell.vertices_[first.vertex_];
    const auto   chord  = shell.vertices_[last.vertex_] - start;
    const double length = glm::length(chord);
    if (!(length > epsilon)) {
        return false;
    }
    const auto direction = chord / length;
    double     previous  = 0.;
    for (std::size_t i = 1; i < controls.size(); ++i) {
        const auto p          = controls[i];
        const auto projection = glm::dot(glm::dvec3(p) / p.w - start, direction);
        if (!(projection > previous + epsilon)) {
            return false;
        }
        previous = projection;
    }

    /* Walk both exterior chains without the seam. Every oriented perimeter edge
     * must support the entire polygon and strictly contain the interior poles.
     */
    const auto count = shell.loops_[first.loop_].size_ + shell.loops_[last.loop_].size_ - 2;
    const auto cost  = std::size_t(count) * (count + controls.size());
    if (count < 3 || cost > work) {
        return false;
    }
    work -= cost;
    std::vector<unsigned> ring;
    ring.reserve(count);
    for (const unsigned end : {pair.x, pair.y}) {
        for (auto id = shell.uses_[end].next_; id != end; id = shell.uses_[id].next_) {
            const auto& use  = shell.uses_[id];
            const auto& trim = g.curves_[use.edge_];
            if ((trim && trim->Controls().size() > 2) ||
                std::ranges::find(ring, use.vertex_) != ring.end()) {
                return false;
            }
            ring.push_back(use.vertex_);
        }
    }
    bool contained = true;
    for (unsigned j = 0; j < count; ++j) {
        const auto p      = shell.vertices_[ring[j]];
        const auto q      = shell.vertices_[ring[(j + 1) % count]];
        const auto inward = glm::cross(normal, q - p);
        const auto scale  = glm::length(inward);
        if (!(scale > epsilon) || std::abs(glm::dot(p - start, normal)) > epsilon) {
            return false;
        }
        for (const auto vertex : ring) {
            if (glm::dot(shell.vertices_[vertex] - p, inward) < -epsilon * scale) {
                return false;
            }
        }
        for (const auto h : controls.subspan(1, controls.size() - 2)) {
            if (!(glm::dot(glm::dvec3(h) / h.w - p, inward) > epsilon * scale)) {
                contained = false;
                break;
            }
        }
    }
    if (contained) {
        return true;
    }

    /* A control outside a supporting line need not imply that the arc escapes.
     * Tighten only the uncertain spans, keeping the original edge untouched.
     */
    const auto certify =
        [&](auto&& self, const Curve& segment, bool left, bool right, unsigned depth) -> bool {
        const auto row = segment.Controls();
        if (count * row.size() > work) {
            return false;
        }
        work -= count * row.size();
        for (unsigned j = 0; j < count; ++j) {
            const auto p      = shell.vertices_[ring[j]];
            const auto inward = glm::cross(normal, shell.vertices_[ring[(j + 1) % count]] - p);
            const auto margin = epsilon * glm::length(inward);
            for (std::size_t k = left; k < row.size() - right; ++k) {
                if (glm::dot(glm::dvec3(row[k]) / row[k].w - p, inward) > margin) {
                    continue;
                }
                if (!depth || k == 0 || k + 1 == row.size()) {
                    return false;
                }
                const auto r      = segment.Space().Range();
                auto       halves = segment.Split(std::midpoint(r.x, r.y));
                return halves && self(self, halves->first, left, false, depth - 1) &&
                       self(self, halves->second, false, right, depth - 1);
            }
        }
        refined.insert(refined.end(), row.begin(), row.end());
        return true;
    };
    return certify(certify, curve, true, true, 16);
}

}

#endif
