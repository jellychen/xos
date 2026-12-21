/**
 * @file contour-index.cc
 * @brief Prunes entire contour chains by their bounds and the parity of their endpoints.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "contour-index.h"

#include <algorithm>
#include <limits>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Builds a separate hierarchy for each closed planar loop.
 * @param body Immutable body retaining the referenced uses.
 * @param face Valid face with straight trims.
 */
ContourIndex::ContourIndex(const Body& body, std::size_t face) : face_(face) {
    const auto& shell = body.Shell();
    const auto& plane = shell.geometry_
                            ? std::get<PlaneForm>(*shell.geometry_->surfaces_[face].Form())
                            : shell.faces_[face].plane_;
    const auto  area  = glm::length(glm::cross(plane.du_, plane.dv_));
    scale_            = glm::dvec2(glm::length(plane.dv_), glm::length(plane.du_)) / area;
    const auto magnitude =
        glm::length(plane.origin_) + glm::length(plane.du_) + glm::length(plane.dv_);
    slack_ = 64. * std::numeric_limits<double>::epsilon() * (1. + magnitude * scale_);
    nodes_.reserve(body.FaceEdges(face).size() / 2 + body.FaceLoops(face).size());
    for (const auto& loop : body.FaceLoops(face)) {
        Append(shell, loop.first_, std::size_t(loop.first_) + loop.size_);
    }
}

/**
 * @brief Preserves the topological chain order while bisecting the edge range.
 * @param shell Original boundary.
 * @param first First directed use.
 * @param end Exclusive end in the same ring.
 */
void ContourIndex::Append(const Boundary& shell, std::size_t first, std::size_t end) {
    const auto root = nodes_.size();
    nodes_.push_back({{}, {}, first, end, 0});
    if (end - first <= 8) {
        auto& node = nodes_[root];
        node.low_ = node.high_ = shell.uses_[shell.uses_[end - 1].next_].uv_;
        for (auto i = first; i < end; ++i) {
            const auto p = shell.uses_[i].uv_;
            node.low_    = glm::min(node.low_, p);
            node.high_   = glm::max(node.high_, p);
        }
    } else {
        const auto mid = std::midpoint(first, end);
        Append(shell, first, mid);
        const auto right = nodes_.size();
        Append(shell, mid, end);
        nodes_[root].low_  = glm::min(nodes_[root + 1].low_, nodes_[right].low_);
        nodes_[root].high_ = glm::max(nodes_[root + 1].high_, nodes_[right].high_);
    }
    nodes_[root].skip_ = nodes_.size();
}

/**
 * @brief Counts half-open crossings while checking actual model distances near the trim.
 * @param shell Boundary matching the index.
 * @param uv Projected point.
 * @param point World point.
 * @param accept Nonnegative world tolerance.
 * @return Closed membership with the supplied distance band.
 */
bool ContourIndex::Contains(const Boundary& shell, glm::dvec2 uv, glm::dvec3 point, double accept)
    const noexcept {
    const auto pad = Padding(uv, accept);
    const auto lo = uv - pad, hi = uv + pad;
    bool       odd = false;
    for (std::size_t i = 0; i < nodes_.size();) {
        const auto& node = nodes_[i++];
        if (node.high_.x < lo.x || node.high_.y < lo.y || node.low_.y > hi.y) {
            i = node.skip_;
            continue;
        }
        /*
         * For a chain strictly right of the test point, all horizontal crossings
         * count. Interior endpoints occur twice and cancel modulo two.
         */
        if (node.low_.x > hi.x) {
            const auto start  = shell.uses_[node.first_].uv_;
            const auto finish = shell.uses_[shell.uses_[node.end_ - 1].next_].uv_;
            odd ^= (start.y > uv.y) != (finish.y > uv.y);
            i = node.skip_;
            continue;
        }
        if (i != node.skip_) {
            continue;
        }
        for (auto j = node.first_; j < node.end_; ++j) {
            const auto& use  = shell.uses_[j];
            const auto& next = shell.uses_[use.next_];
            const auto  a = use.uv_, b = next.uv_;
            if ((a.y > uv.y) != (b.y > uv.y)) {
                odd ^= uv.x < a.x + (b.x - a.x) * ((uv.y - a.y) / (b.y - a.y));
            }
            if (std::max(a.x, b.x) < lo.x || std::min(a.x, b.x) > hi.x ||
                std::max(a.y, b.y) < lo.y || std::min(a.y, b.y) > hi.y) {
                continue;
            }
            const auto origin = shell.vertices_[use.vertex_],
                       delta  = shell.vertices_[next.vertex_] - origin;
            const auto t =
                std::clamp(glm::dot(point - origin, delta) / glm::dot(delta, delta), 0., 1.);
            if (glm::distance(point, origin + t * delta) <= accept) {
                return true;
            }
        }
    }
    return odd;
}

}
