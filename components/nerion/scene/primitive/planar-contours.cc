/**
 * @file planar-contours.cc
 * @brief Polygon validation, hole bridging and ear clipping for procedural meshes.
 */

#include "planar-contours.h"
#include "surface.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <numeric>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Compute twice the signed area of a triangle in the contour plane.
 * @param a First point.
 * @param b Second point.
 * @param c Third point.
 * @return Positive value for a left turn.
 */
[[nodiscard]] double Turn(glm::dvec2 a, glm::dvec2 b, glm::dvec2 c) {
    const auto ab = b - a;
    const auto ac = c - a;
    return ab.x * ac.y - ab.y * ac.x;
}

/**
 * @brief Check whether a collinear point lies within a segment.
 * @param a First endpoint.
 * @param b Second endpoint.
 * @param p Point known to be collinear with the segment.
 * @return True on or between the endpoints.
 */
[[nodiscard]] bool Between(glm::dvec2 a, glm::dvec2 b, glm::dvec2 p) {
    return glm::dot(p - a, p - b) <= 0;
}

/**
 * @brief Find crossings and collinear contact between two segments.
 * @param a First endpoint of the first segment.
 * @param b Second endpoint of the first segment.
 * @param c First endpoint of the second segment.
 * @param d Second endpoint of the second segment.
 * @return True when the segments share any point.
 */
[[nodiscard]] bool Intersects(glm::dvec2 a, glm::dvec2 b, glm::dvec2 c, glm::dvec2 d) {
    const auto ac = Turn(a, b, c);
    const auto ad = Turn(a, b, d);
    const auto ca = Turn(c, d, a);
    const auto cb = Turn(c, d, b);
    // A vertex exactly on an edge is contact, even when the segments do not strictly cross.
    return (ac == 0 && Between(a, b, c)) || (ad == 0 && Between(a, b, d)) ||
           (ca == 0 && Between(c, d, a)) || (cb == 0 && Between(c, d, b)) ||
           ((ac < 0 && ad > 0) || (ac > 0 && ad < 0)) && ((ca < 0 && cb > 0) || (ca > 0 && cb < 0));
}

/**
 * @brief Determine whether a point is inside a simple contour.
 * @param loop Contour ordered in either direction.
 * @param point Point known not to lie on a loop edge.
 * @return True after an odd number of ray crossings.
 */
[[nodiscard]] bool Contains(std::span<const glm::dvec2> loop, glm::dvec2 point) {
    bool inside = false;
    auto a      = loop.back();
    for (const auto b : loop) {
        // Half-open Y intervals count a shared end vertex only once.
        if ((a.y > point.y) != (b.y > point.y) &&
            point.x < std::lerp(a.x, b.x, (point.y - a.y) / (b.y - a.y))) {
            inside = !inside;
        }
        a = b;
    }
    return inside;
}

/**
 * @brief Expose one contour as a view into its packed point array.
 * @param contours Normalized contours.
 * @param index Loop index, with zero identifying the exterior.
 * @return Complete point sequence without duplicating the closing vertex.
 */
[[nodiscard]] std::span<const glm::dvec2> Loop(const PlanarContours& contours, std::size_t index) {
    const auto start = contours.starts_[index];
    return std::span{contours.points_}.subspan(start, contours.starts_[index + 1] - start);
}

/**
 * @brief Remove redundant points, check local winding and append one canonical loop.
 * @param contours Destination packed loops.
 * @param input Exterior or hole contour.
 * @param outer True for the exterior counterclockwise loop.
 */
void AppendLoop(PlanarContours& contours, std::span<const Vec2> input, bool outer) {
    std::vector<glm::dvec2> points;
    points.reserve(input.size());
    for (const auto point : input) {
        const glm::dvec2 p{point.x_, point.y_};
        if (!std::isfinite(p.x) || !std::isfinite(p.y)) {
            throw std::invalid_argument("Contour coordinates must be finite");
        }
        if (points.empty() || points.back() != p) {
            points.push_back(p);
        }
    }
    if (points.size() > 1 && points.back() == points.front()) {
        points.pop_back();
    }
    // Remove straight-through vertices to prevent zero-area ears, including at the seam.
    std::size_t i = 0;
    while (points.size() >= 3 && i < points.size()) {
        const auto a = points[(i + points.size() - 1) % points.size()];
        const auto b = points[i];
        const auto c = points[(i + 1) % points.size()];
        if (Turn(a, b, c) == 0 && Between(a, c, b)) {
            points.erase(points.begin() + static_cast<std::ptrdiff_t>(i));
            i = i > 0 ? i - 1 : 0;
        } else {
            ++i;
        }
    }
    if (points.size() < 3) {
        throw std::invalid_argument("A contour requires at least three noncollinear points");
    }
    double area = 0;
    for (std::size_t j = 1; j + 1 < points.size(); ++j) {
        area += Turn(points.front(), points[j], points[j + 1]);
    }
    if (area == 0) {
        throw std::invalid_argument("A contour must enclose a nonzero area");
    }
    if ((area > 0) != outer) {
        std::reverse(points.begin() + 1, points.end());
    }
    const auto total = CheckedElements(std::uint64_t{contours.points_.size()} + points.size(), 1);
    contours.points_.insert(contours.points_.end(), points.begin(), points.end());
    contours.starts_.push_back(static_cast<std::uint32_t>(total));
}

/**
 * @brief Decide whether joining two contour vertices stays inside the filled area.
 * @param contours Packed input loops.
 * @param polygon Exterior walk including all bridges already added.
 * @param from Outer walk vertex.
 * @param to Vertex on the hole being integrated.
 * @return True if the open segment crosses neither a boundary nor an existing bridge.
 */
[[nodiscard]] bool VisibleBridge(
    const PlanarContours&          contours,
    std::span<const std::uint32_t> polygon,
    std::uint32_t                  from,
    std::uint32_t                  to) {
    const auto& points  = contours.points_;
    const auto  a       = points[from];
    const auto  b       = points[to];
    const auto  crosses = [&](std::uint32_t first, std::uint32_t second) {
        if (first == from || first == to || second == from || second == to) {
            return false;
        }
        return Intersects(a, b, points[first], points[second]);
    };
    const auto middle = (a + b) * 0.5;
    if (!Contains(Loop(contours, 0), middle)) {
        return false;
    }
    for (std::size_t loop = 0; loop + 1 < contours.starts_.size(); ++loop) {
        if (loop != 0 && Contains(Loop(contours, loop), middle)) {
            return false;
        }
        const auto first = contours.starts_[loop];
        const auto end   = contours.starts_[loop + 1];
        for (auto point = first; point < end; ++point) {
            if (crosses(point, point + 1 == end ? first : point + 1)) {
                return false;
            }
        }
    }
    auto previous = polygon.back();
    for (const auto point : polygon) {
        if (crosses(previous, point)) {
            return false;
        }
        previous = point;
    }
    return true;
}

}  // namespace

/**
 * @brief Canonicalize contours and reject overlaps, self-intersections and nested holes.
 * @param boundary Outer simple polygon.
 * @param holes Zero or more holes strictly inside the outer polygon.
 * @return Counterclockwise exterior and clockwise interior loops.
 */
PlanarContours LoadContours(
    std::span<const Vec2>              boundary,
    std::span<const std::vector<Vec2>> holes) {
    PlanarContours result{.starts_ = {0}};
    AppendLoop(result, boundary, true);
    for (const auto& hole : holes) {
        AppendLoop(result, hole, false);
    }
    for (std::size_t a = 0; a + 1 < result.starts_.size(); ++a) {
        const auto loop = Loop(result, a);
        for (std::size_t b = 0; b <= a; ++b) {
            const auto other = Loop(result, b);
            // For one loop, adjacent edges meet at their common vertex by construction.
            for (std::size_t i = 0; i < loop.size(); ++i) {
                const auto next = (i + 1) % loop.size();
                for (std::size_t j = 0; j < (a == b ? i : other.size()); ++j) {
                    const auto otherNext = (j + 1) % other.size();
                    if (a == b && (next == j || i == otherNext)) {
                        continue;
                    }
                    if (Intersects(loop[i], loop[next], other[j], other[otherNext])) {
                        throw std::invalid_argument("Contour edges intersect");
                    }
                }
            }
            if (a != b && (Contains(other, loop.front()) != (b == 0) ||
                           (b != 0 && Contains(loop, other.front())))) {
                throw std::invalid_argument(
                    "Holes must be disjoint and strictly inside the boundary");
            }
        }
    }
    return result;
}

/**
 * @brief Integrate each hole into the exterior walk and clip empty convex ears.
 * @param contours Validated planar loops.
 * @return Triangles with the original contour point indices and +Z winding.
 */
std::vector<std::uint32_t> TriangulateContours(const PlanarContours& contours) {
    const auto& points      = contours.points_;
    const auto  holes       = contours.starts_.size() - 2;
    const auto  vertexCount = CheckedElements(std::uint64_t{points.size()} + 2 * holes, 1);
    std::vector<std::uint32_t> triangles;
    triangles.reserve(CheckedElements(vertexCount - 2, 1, 3));
    std::vector<std::uint32_t> polygon(contours.starts_[1]);
    std::iota(polygon.begin(), polygon.end(), 0u);
    polygon.reserve(vertexCount);

    for (std::size_t loop = 1; loop <= holes; ++loop) {
        const auto  start    = contours.starts_[loop];
        const auto  end      = contours.starts_[loop + 1];
        double      distance = std::numeric_limits<double>::infinity();
        std::size_t outer    = 0;
        auto        inner    = start;
        // Find a shortest visible bridge. Restricting the bridge to a single ray can introduce
        // a new cap vertex that would need to split a corresponding extruded side.
        for (std::size_t i = 0; i < polygon.size(); ++i) {
            const auto a      = points[polygon[(i + polygon.size() - 1) % polygon.size()]];
            const auto b      = points[polygon[i]];
            const auto c      = points[polygon[(i + 1) % polygon.size()]];
            const bool convex = Turn(a, b, c) > 0;
            for (auto h = start; h < end; ++h) {
                const bool incoming = Turn(a, b, points[h]) >= 0;
                const bool outgoing = Turn(b, c, points[h]) >= 0;
                // A duplicated bridge endpoint can have two distinct interior sectors.
                const bool enters = convex ? incoming && outgoing : incoming || outgoing;
                const auto delta  = points[h] - b;
                const auto length = glm::dot(delta, delta);
                if (enters && length < distance &&
                    VisibleBridge(contours, polygon, polygon[i], h)) {
                    distance = length;
                    outer    = i;
                    inner    = h;
                }
            }
        }
        if (!std::isfinite(distance)) {
            throw std::invalid_argument("Unable to join a hole to the contour boundary");
        }
        std::vector<std::uint32_t> bridge;
        bridge.reserve(end - start + 2);
        for (auto offset = 0u; offset < end - start; ++offset) {
            bridge.push_back(start + (inner - start + offset) % (end - start));
        }
        bridge.push_back(inner);
        bridge.push_back(polygon[outer]);
        polygon.insert(
            polygon.begin() + static_cast<std::ptrdiff_t>(outer + 1), bridge.begin(), bridge.end());
    }

    while (polygon.size() > 3) {
        bool clipped = false;
        for (std::size_t i = 0; i < polygon.size(); ++i) {
            const auto a = polygon[(i + polygon.size() - 1) % polygon.size()];
            const auto b = polygon[i];
            const auto c = polygon[(i + 1) % polygon.size()];
            if (Turn(points[a], points[b], points[c]) <= 0) {
                continue;
            }
            // Duplicate bridge endpoints refer to the same corner. Other boundary points on a
            // candidate triangle would produce an overlapping or disconnected triangulation.
            const auto blocked = std::ranges::any_of(polygon, [&](const auto p) {
                return p != a && p != b && p != c && Turn(points[a], points[b], points[p]) >= 0 &&
                       Turn(points[b], points[c], points[p]) >= 0 &&
                       Turn(points[c], points[a], points[p]) >= 0;
            });
            if (!blocked) {
                triangles.insert(triangles.end(), {a, b, c});
                polygon.erase(polygon.begin() + static_cast<std::ptrdiff_t>(i));
                clipped = true;
                break;
            }
        }
        if (!clipped) {
            throw std::invalid_argument("Contour triangulation could not remove another ear");
        }
    }
    if (Turn(points[polygon[0]], points[polygon[1]], points[polygon[2]]) > 0) {
        triangles.insert(triangles.end(), polygon.begin(), polygon.end());
    }
    return triangles;
}

}  // namespace XOS::Nerion::Detail
