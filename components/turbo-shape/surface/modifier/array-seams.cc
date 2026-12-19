/**
 * @file array-seams.cc
 * @brief Resolves seam vertices without joining unrelated interior features.
 */

#include "array-seams.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::TS::Surface::Detail {

/**
 * @brief Indexes only still-open samples on the adjacent member and optional first member.
 * @param mesh Private array before adding the next member.
 * @param rim Original boundary handles.
 * @param positions Coordinates evaluated directly from the control mesh.
 * @param distance Absolute weld distance.
 * @param close Whether the first member can participate in this join.
 * @param copy Unpublished destination handles.
 * @return True if all matches are unique and no endpoint is consumed twice.
 */
bool ArraySeams::Match(
    const Mesh&             mesh,
    std::span<const Vertex> rim,
    std::span<const Point>  positions,
    double                  distance,
    bool                    close,
    ArrayCopy&              copy) {
    if (previous_.empty()) {
        previous_.assign(rim.begin(), rim.end());
    }
    targets_.clear();
    for (auto v : previous_) {
        if (mesh.IsBoundary(v)) {
            targets_.push_back(v);
        }
    }
    if (close) {
        /*
         * A vertex on the rotation axis can already belong to both members.
         * Count a shared handle only once when closing the last gap.
         */
        for (auto v : rim) {
            if (mesh.IsBoundary(v)) {
                targets_.push_back(v);
            }
        }
        std::sort(targets_.begin(), targets_.end());
        targets_.erase(std::unique(targets_.begin(), targets_.end()), targets_.end());
    }
    if (targets_.empty()) {
        return true;
    }
    if (targets_.size() > std::numeric_limits<uint32_t>::max() / 2) {
        return false;
    }

    const auto bounds = [](const Point& point) {
        const glm::dvec3 p(point[0], point[1], point[2]);
        return XOS::TS::Detail::Bounds{p, p};
    };
    points_.clear();
    points_.reserve(targets_.size());
    for (auto v : targets_) {
        points_.push_back(bounds(mesh.GetPosition(v)));
    }

    /*
     * Tiny section profiles cost less to scan than to partition at every
     * member. Both branches use the same inclusive Euclidean radius test.
     */
    constexpr size_t kDirectLimit = 12;
    if (targets_.size() > kDirectLimit) {
        tree_.Build(points_);
    }
    claimed_.assign(targets_.size(), 0);
    for (auto v : rim) {
        const auto query     = bounds(positions[v.Index()]);
        size_t     match     = targets_.size();
        bool       ambiguous = false;
        const auto test      = [&](uint32_t index) {
            const auto d = query.low_ - points_[index].low_;
            if (std::abs(d.x) <= distance && std::abs(d.y) <= distance &&
                std::abs(d.z) <= distance && std::hypot(d.x, d.y, d.z) <= distance) {
                ambiguous |= match != targets_.size() || claimed_[index];
                match = index;
            }
        };
        if (targets_.size() <= kDirectLimit) {
            for (uint32_t j = 0; j < targets_.size(); ++j) {
                test(j);
            }
        } else {
            tree_.Overlap(query, distance, test);
        }
        if (ambiguous) {
            return false;
        }
        if (match != targets_.size()) {
            claimed_[match]           = 1;
            copy.vertices_[v.Index()] = targets_[match];
        }
    }
    return true;
}

/**
 * @brief Keeps only the incoming boundary for the next spatial query.
 * @param rim Original boundary handles.
 * @param copy Accepted correspondence of the current member.
 */
void ArraySeams::Advance(std::span<const Vertex> rim, const ArrayCopy& copy) {
    previous_.clear();
    for (auto v : rim) {
        previous_.push_back(copy.vertices_[v.Index()]);
    }
}

}
