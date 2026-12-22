/**
 * @file triangle-patch.cc
 * @brief Fills triangular mesh boundaries by minimizing corner and dihedral angles.
 */

#include "triangle-repair.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <unordered_map>

namespace XOS::TS::SoupDoctor::Detail {
namespace {

using Normals = std::pmr::unordered_map<uint64_t, Point>;

/**
 * @brief Encodes one directed edge with no permutation of its endpoints.
 * @param from Origin vertex.
 * @param to Destination vertex.
 * @return Packed pair used to find the opposite triangle.
 */
uint64_t Key(uint32_t from, uint32_t to) {
    return (uint64_t(from) << 32) | to;
}

/**
 * @brief Determines the angle between two nonzero vectors at double precision.
 * @param left First unit vector.
 * @param right Second unit vector.
 * @return Unsigned angle in radians.
 */
double Angle(const Point& left, const Point& right) {
    return std::acos(std::clamp(glm::dot(left, right), -1., 1.));
}

/**
 * @brief Chooses an admissible ear with the smallest sum of three angles.
 * @param map Coordinates and previously advanced triangles.
 * @param ring Remaining oriented boundary.
 * @param normals Directed sides of all triangles already present.
 * @return Ear tip, or the ring length if no admissible triangle remains.
 */
size_t SelectEar(const PolygonMap& map, const Ring& ring, const Normals& normals) {
    double best     = std::numeric_limits<double>::infinity();
    size_t selected = ring.size();
    for (size_t tip = 0; tip < ring.size(); ++tip) {
        const auto previous = ring[(tip + ring.size() - 1) % ring.size()];
        const auto current  = ring[tip];
        const auto next     = ring[(tip + 1) % ring.size()];
        if (ring.size() > 3 &&
            (normals.contains(Key(previous, next)) || normals.contains(Key(next, previous)))) {
            continue;
        }

        const auto first  = normals.find(Key(current, previous));
        const auto second = normals.find(Key(next, current));
        if (first == normals.end() || second == normals.end()) {
            continue;
        }

        const Point origin = map.points_[current];
        const Point left   = Point(map.points_[previous]) - origin;
        const Point right  = Point(map.points_[next]) - origin;
        const Point area   = glm::cross(right, left);
        if (!(glm::length(area) > 2 * map.area_)) {
            continue;
        }
        const auto   normal     = glm::normalize(area);
        const auto   angle      = Angle(glm::normalize(left), glm::normalize(right));
        const auto   firstTurn  = Angle(normal, first->second);
        const auto   secondTurn = Angle(normal, second->second);
        const auto   reversed = (firstTurn == std::numbers::pi) + (secondTurn == std::numbers::pi);
        const double score =
            reversed ? reversed * 4 * std::numbers::pi : angle + firstTurn + secondTurn;
        if (score < best) {
            best     = score;
            selected = tip;
        }
    }
    return selected;
}

/**
 * @brief Indexes the three incident sides of a retained or newly created triangle.
 * @param points Working positions.
 * @param ring Triangle in material winding.
 * @param normals Dictionary of side normals.
 * @return False on repeated direction or zero area.
 */
bool IndexTriangle(std::span<const glm::vec3> points, const Ring& ring, Normals& normals) {
    const Point origin = points[ring[0]];
    const auto  area = glm::cross(Point(points[ring[1]]) - origin, Point(points[ring[2]]) - origin);
    if (!(glm::dot(area, area) > 0)) {
        return false;
    }

    const auto normal = glm::normalize(area);
    for (size_t side = 0; side < 3; ++side) {
        if (!normals.emplace(Key(ring[side], ring[(side + 1) % 3]), normal).second) {
            return false;
        }
    }
    return true;
}

}

/**
 * @brief Advances every new polygonal cap to a triangle-only boundary.
 * @param map Candidate after seam closure and simple-loop detection.
 * @return False when the directed front would repeat an existing edge.
 */
bool FillPatches(PolygonMap& map) {
    const auto first = std::ranges::find_if(
        map.polygons_, [](const Polygon& polygon) { return polygon.ring_.size() > 3; });
    if (first == map.polygons_.end()) {
        return true;
    }

    Arena   scratch;
    Normals normals{scratch.Resource()};
    normals.reserve(map.polygons_.size() * 3);
    for (const auto& polygon : map.polygons_) {
        if (polygon.ring_.size() == 3 && !IndexTriangle(map.points_, polygon.ring_, normals)) {
            return false;
        }
    }

    /*
     * Keep the advancing outline outside the polygon vector while appending new
     * triangles. Reallocation of the vector must not invalidate the active ring.
     */
    const auto count = map.polygons_.size();
    for (size_t face = first - map.polygons_.begin(); face < count; ++face) {
        if (map.polygons_[face].ring_.size() == 3) {
            continue;
        }
        const auto owner = map.polygons_[face].owner_;
        auto       ring  = std::move(map.polygons_[face].ring_);
        while (ring.size() > 3) {
            const auto tip = SelectEar(map, ring, normals);
            if (tip == ring.size()) {
                return false;
            }
            Ring triangle{
                ring[(tip + ring.size() - 1) % ring.size()],
                ring[tip],
                ring[(tip + 1) % ring.size()]};
            if (!IndexTriangle(map.points_, triangle, normals)) {
                return false;
            }
            map.polygons_.push_back({owner, std::move(triangle)});
            ring.erase(ring.begin() + tip);
        }
        if (!IndexTriangle(map.points_, ring, normals)) {
            return false;
        }
        map.polygons_[face].ring_ = std::move(ring);
    }
    return true;
}

}
