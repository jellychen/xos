/**
 * @file junctions.cc
 * @brief Resolves mismatched edge sampling on planar source faces with original vertex ids.
 */

#include "junctions.h"

#include "base/math/nearest.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::TS::SoupDoctor::Detail {
namespace {

using Point = glm::dvec3;

/**
 * @brief Combines two ids without losing the direction of the long side.
 * @param from Start of the half-edge on the source face.
 * @param to End of that half-edge.
 * @return Packed directed pair.
 */
uint64_t Key(uint32_t from, uint32_t to) {
    return (uint64_t(from) << 32) | to;
}

/**
 * @brief Rejects retessellation of warped owners whose diagonals define their shape.
 * @param map Working positions and effective geometric tolerance.
 * @param ring Original face in traversal order.
 * @param side Position of the long edge's first vertex.
 * @return True when all vertices lie on one supporting plane within rounding tolerance.
 */
bool Planar(const PolygonMap& map, const Ring& ring, size_t side) {
    if (ring.size() == 3) {
        return true;
    }

    /*
     * Choose the corner most distant from the long edge for a stable plane.
     */
    const auto origin = Point(map.points_[ring[side]]);
    const auto axis   = Point(map.points_[ring[(side + 1) % ring.size()]]) - origin;
    Point      normal(0);
    for (auto vertex : ring) {
        const auto candidate = glm::cross(axis, Point(map.points_[vertex]) - origin);
        if (Math::Nearest::Squared(candidate) > Math::Nearest::Squared(normal)) {
            normal = candidate;
        }
    }

    const auto magnitude = glm::length(normal);
    if (!(magnitude > 0)) {
        return false;
    }
    const auto tolerance = std::min(
        map.Length(ring.front()), 4 * std::numeric_limits<float>::epsilon() * glm::length(axis));
    return std::ranges::all_of(ring, [&](uint32_t vertex) {
        return std::abs(glm::dot(Point(map.points_[vertex]) - origin, normal)) <=
               tolerance * magnitude;
    });
}

}

/**
 * @brief Distinguishes a retraced straight seam from a genuine hole.
 * @param map Immutable working coordinates.
 * @param rim Proposed cap in reverse boundary order.
 * @return True when all intermediate vertices occur strictly in order along one edge.
 */
bool Junctions::Collect(const PolygonMap& map, Ring& rim) {
    /*
     * The longest side closes the chain. Starting immediately after that side
     * gives the chain in the direction of the original coarse half-edge.
     */
    const auto point   = [&](size_t index) { return Point(map.points_[rim[index % rim.size()]]); };
    size_t     start   = 0;
    double     longest = 0;
    for (size_t side = 0; side < rim.size(); ++side) {
        const auto squared = Math::Nearest::Squared(point(side + 1) - point(side));
        if (squared > longest) {
            longest = squared;
            start   = (side + 1) % rim.size();
        }
    }
    const auto floor = map.Length(rim.front());
    if (longest <= floor * floor) {
        return false;
    }

    /*
     * Cap the tolerance by local floating-point precision. A large stitch
     * distance must not turn a real narrow opening into a removable crack.
     */
    const auto origin = point(start);
    const auto axis   = point(start + rim.size() - 1) - origin;
    const auto tolerance =
        std::min(floor, 4 * std::numeric_limits<float>::epsilon() * std::sqrt(longest));
    double previous = 0;
    for (size_t step = 1; step + 1 < rim.size(); ++step) {
        const auto delta    = point(start + step) - origin;
        const auto distance = glm::dot(axis, delta);
        if (distance <= previous || distance >= longest ||
            Math::Nearest::Squared(glm::cross(axis, delta)) > tolerance * tolerance * longest) {
            return false;
        }
        previous = distance;
    }

    std::rotate(rim.begin(), rim.begin() + start, rim.end());
    const auto edge = Key(rim.front(), rim.back());
    return chains_.try_emplace(edge, std::move(rim)).second;
}

/**
 * @brief Subdivides coarse sides in place while preserving face order and chart ownership.
 * @param map Private working mesh.
 * @param firstCap Number of faces before filling holes.
 * @param details Records conformed edges independently of newly filled holes.
 * @return False if not every scheduled edge was consumed exactly once.
 */
bool Junctions::Apply(PolygonMap& map, size_t firstCap, RepairDetails& details) const {
    if (chains_.empty()) {
        return true;
    }

    /*
     * Build a replacement only after the first hit. A single polygon may
     * contain multiple long sides, including the side closing its ring.
     */
    size_t applied = 0;
    for (size_t face = 0; face < firstCap; ++face) {
        auto&  ring = map.polygons_[face].ring_;
        Ring   expanded(ring.get_allocator());
        size_t copied = 0;
        for (size_t i = 0; i < ring.size(); ++i) {
            const auto found = chains_.find(Key(ring[i], ring[(i + 1) % ring.size()]));
            if (found == chains_.end()) {
                continue;
            }
            if (!Planar(map, ring, i)) {
                return false;
            }

            const auto& chain = found->second;
            if (!copied) {
                expanded.reserve(ring.size() + chain.size() - 2);
            }
            expanded.insert(expanded.end(), ring.begin() + copied, ring.begin() + i + 1);
            expanded.insert(expanded.end(), chain.begin() + 1, chain.end() - 1);
            copied = i + 1;
            ++applied;
        }
        if (copied) {
            expanded.insert(expanded.end(), ring.begin() + copied, ring.end());
            ring.swap(expanded);
        }
    }
    details.conformed_edges_ += applied;
    return applied == chains_.size();
}

}
