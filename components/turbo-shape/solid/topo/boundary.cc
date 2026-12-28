/**
 * @file boundary.cc
 * @brief Verifies shell topology before geometric data is published.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "boundary.h"
#include "ball-form.h"
#include "periodic-turn.h"

#include <algorithm>
#include <limits>

namespace XOS::TS::Solid {

/**
 * @brief Checks dense ownership, edge pairing, single vertex fans and connected faces.
 * @return True for a single combinatorially closed oriented manifold.
 */
bool Boundary::IsClosedManifold() const {
    /*
     * A complete sphere has a single two-sided seam with two polar ends.
     * Require the exact generating surface before admitting that incidence.
     */
    if (geometry_ && geometry_->ball_) {
        return geometry_->ball_->Closed(*this);
    }
    constexpr auto kNone = std::numeric_limits<std::uint32_t>::max();
    /*
     * A full circular edge starts and ends at the same vertex. Each wall has
     * two opposite uses of its single meridian at distinct parameter limits.
     * Only the exact, verified sweep may use this incidence.
     */
    const bool periodic = geometry_ && geometry_->turn_;
    if (periodic && !geometry_->turn_->Matches(*this)) {
        return false;
    }
    if ((!periodic && (vertices_.size() < 4 || faces_.size() < 4 || edges_.size() < 6)) ||
        uses_.size() > kNone || vertices_.size() > uses_.size() || loops_.size() > uses_.size() ||
        faces_.size() > loops_.size() || uses_.size() % 2 || edges_.size() != uses_.size() / 2) {
        return false;
    }

    /*
     * Validate all ranges and indices before following a single cross-reference.
     */
    std::vector<std::uint32_t> owner(vertices_.size(), kNone);
    std::size_t                loop = 0, use = 0;
    for (std::size_t f = 0; f < faces_.size(); ++f) {
        const auto& face = faces_[f];
        if (face.first_ != loop || !face.size_ || face.size_ > loops_.size() - loop) {
            return false;
        }
        for (unsigned l = 0; l < face.size_; ++l, ++loop) {
            const auto& ring = loops_[loop];
            if (ring.face_ != f || ring.first_ != use ||
                ring.size_ < (periodic    ? 1u
                              : geometry_ ? 2u
                                          : 3u) ||
                ring.size_ > uses_.size() - use) {
                return false;
            }
            for (unsigned j = 0; j < ring.size_; ++j, ++use) {
                const auto& u = uses_[use];
                if (u.loop_ != loop || u.vertex_ >= vertices_.size() ||
                    (!periodic && owner[u.vertex_] == f) || u.edge_ >= edges_.size() ||
                    u.twin_ >= uses_.size() ||
                    u.next_ != (j + 1 == ring.size_ ? ring.first_ : use + 1)) {
                    return false;
                }
                owner[u.vertex_] = std::uint32_t(f);
            }
        }
    }
    if (loop != loops_.size() || use != uses_.size()) {
        return false;
    }

    /*
     * Two uses must traverse their shared edge in opposite directions. The only allowed
     * same-face pairs are proven opposite sides of a periodic parameter domain.
     */
    for (std::size_t i = 0; i < edges_.size(); ++i) {
        const auto a = edges_[i].x, b = edges_[i].y;
        if (a >= use || b >= use || a == b) {
            return false;
        }
        const auto& p = uses_[a];
        const auto& q = uses_[b];
        if (p.edge_ != i || q.edge_ != i || p.twin_ != b || q.twin_ != a ||
            (!periodic && p.vertex_ == q.vertex_) || p.vertex_ != uses_[q.next_].vertex_ ||
            q.vertex_ != uses_[p.next_].vertex_ ||
            (!periodic && loops_[p.loop_].face_ == loops_[q.loop_].face_)) {
            return false;
        }
    }

    /*
     * Successor after the twin permutes the outgoing uses of each vertex.
     * A second orbit at the same vertex would be a pinch.
     */
    std::vector<unsigned char> visited(use);
    std::fill(owner.begin(), owner.end(), kNone);
    for (std::size_t i = 0; i < use; ++i) {
        if (visited[i]) {
            continue;
        }
        const auto v = uses_[i].vertex_;
        if (owner[v] != kNone) {
            return false;
        }
        owner[v]     = 1;
        auto current = i;
        do {
            visited[current] = 1;
            current          = uses_[uses_[current].twin_].next_;
        } while (current != i);
    }
    if (std::find(owner.begin(), owner.end(), kNone) != owner.end()) {
        return false;
    }

    /*
     * Walk the face adjacency graph across all rings including the walls of holes.
     */
    visited.assign(faces_.size(), 0);
    std::vector<std::uint32_t> pending;
    pending.reserve(faces_.size());
    pending.push_back(0);
    visited[0] = 1;
    for (std::size_t i = 0; i < pending.size(); ++i) {
        const auto& face = faces_[pending[i]];
        for (auto l = face.first_; l < face.first_ + face.size_; ++l) {
            const auto& ring = loops_[l];
            for (auto j = ring.first_; j < ring.first_ + ring.size_; ++j) {
                const auto neighbor = loops_[uses_[uses_[j].twin_].loop_].face_;
                if (!visited[neighbor]) {
                    pending.push_back(neighbor);
                    visited[neighbor] = 1;
                }
            }
        }
    }
    return pending.size() == faces_.size();
}

}
