/**
 * @file face-bridges.cc
 * @brief Opens each slit with one extra diagonal while preserving polygon boundaries.
 */

#include "face-bridges.h"

#include "planar-projection.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <unordered_map>

namespace XOS::TS::Detail {
namespace {

using Point = Projected;

/**
 * @brief Measures the signed turn with extra precision for nearly collinear points.
 * @param a First operand.
 * @param b Second operand.
 * @param c Third operand.
 * @return Computed long double.
 */
long double Turn(const Point& a, const Point& b, const Point& c) {
    return (static_cast<long double>(b[0]) - a[0]) * (static_cast<long double>(c[1]) - a[1]) -
           (static_cast<long double>(b[1]) - a[1]) * (static_cast<long double>(c[0]) - a[0]);
}

/**
 * @brief Tests whether the supplied value lies between the two bounds.
 * @param a First operand.
 * @param b Second operand.
 * @param p Point in model coordinates.
 * @return True if the requested operation succeeds.
 */
bool Between(const Point& a, const Point& b, const Point& p) {
    return p[0] >= std::min(a[0], b[0]) && p[0] <= std::max(a[0], b[0]) &&
           p[1] >= std::min(a[1], b[1]) && p[1] <= std::max(a[1], b[1]);
}

/**
 * @brief Tests the open diagonal against an edge, allowing shared endpoints only.
 * @param a First operand.
 * @param b Second operand.
 * @param u First parameter coordinate.
 * @param v Second parameter coordinate.
 * @return True if the requested operation succeeds.
 */
bool Blocks(const Point& a, const Point& b, const Point& u, const Point& v) {
    const auto x = Turn(a, b, u), y = Turn(a, b, v);
    if (x == 0 && y == 0) {
        return (u != a && u != b && Between(a, b, u)) || (v != a && v != b && Between(a, b, v)) ||
               (a != u && a != v && Between(u, v, a)) || (b != u && b != v && Between(u, v, b)) ||
               ((a == u || a == v) && (b == u || b == v));
    }
    if (a == u || a == v || b == u || b == v) {
        return false;
    }
    if (x == 0 || y == 0) {
        return Between(a, b, x == 0 ? u : v);
    }
    if ((x < 0) == (y < 0)) {
        return false;
    }
    const auto s = Turn(u, v, a), t = Turn(u, v, b);
    return s == 0 || t == 0 || (s < 0) != (t < 0);
}

/**
 * @brief Projects only vertices of the current region, retaining their original indices.
 */
class Region final {
public:

    /**
     * @brief Initializes the region from the supplied parameters.
     * @param points Points in model coordinates.
     * @param normal Normal direction in model space.
     */
    Region(std::span<const glm::dvec3> points, const glm::dvec3& normal)
        : points_(points), axis_(ProjectionAxis(normal)), sign_(normal[axis_] < 0 ? -1 : 1) {
    }

    /**
     * @brief Accesses the element at the requested position.
     * @param i Element index.
     * @return Value at the specified index.
     */
    Point At(unsigned i) const {
        auto p = Project2D(points_[i], axis_);
        p[1] *= sign_;
        return p;
    }

    /**
     * @brief Selects the material sector when a vertex occurs in multiple boundary slots.
     * @param ring Ring.
     * @param i Zero-based element index.
     * @param q Point in model coordinates.
     * @return True if the requested operation succeeds.
     */
    bool InSector(const Contour& ring, size_t i, const Point& q) const {
        const auto a    = At(ring[(i + ring.size() - 1) % ring.size()]);
        const auto b    = At(ring[i]);
        const auto c    = At(ring[(i + 1) % ring.size()]);
        const bool left = Turn(a, b, q) > 0, right = Turn(b, c, q) > 0;
        return Turn(a, b, c) < 0 ? left || right : left && right;
    }

    /**
     * @brief Checks containment by crossing parity, including all detached holes.
     * @param a First operand.
     * @param b Second operand.
     * @param outer Outer.
     * @param holes Holes.
     * @return True if the requested operation succeeds.
     */
    bool Visible(
        const Point&                a,
        const Point&                b,
        const Contour&              outer,
        const std::vector<Contour>& holes) const {
        const Point mid{(a[0] + b[0]) * 0.5, (a[1] + b[1]) * 0.5};
        bool        inside = false;
        auto        trace  = [&](const Contour& ring) {
            auto u = At(ring.back());
            for (auto id : ring) {
                const auto v = At(id);
                if (Blocks(a, b, u, v)) {
                    return false;
                }
                if ((u[1] > mid[1]) != (v[1] > mid[1]) &&
                    ((Turn(u, v, mid) > 0) == (v[1] > u[1]))) {
                    inside = !inside;
                }
                u = v;
            }

            return true;
        };
        if (!trace(outer)) {
            return false;
        }

        for (const auto& hole : holes) {
            if (!trace(hole)) {
                return false;
            }
        }

        return inside;
    }

    /**
     * @brief Finds a short valid connection, favoring balanced polygons on ties.
     * @param outer Outer.
     * @param holes Holes.
     * @param first First element or initial index.
     * @param last Last element or range boundary.
     * @return Connect.
     * @throws std::domain_error No interior chord across the face bridge.
     */
    std::pair<size_t, size_t> Connect(
        const Contour&              outer,
        const std::vector<Contour>& holes,
        size_t                      first,
        size_t                      last) const {
        const bool                split   = holes.empty();
        const auto&               target  = split ? outer : holes.back();
        double                    best    = std::numeric_limits<double>::infinity();
        size_t                    balance = 0;
        std::pair<size_t, size_t> choice{};
        for (size_t i = first; i < last; ++i) {
            if (split && last > first + 1 && outer[first] == outer[last - 1] &&
                (i == first || i == last - 1)) {
                continue;
            }
            const auto a = At(outer[i]);
            for (size_t j = split ? last + 1 : 0; j < target.size(); ++j) {
                const auto   b = At(target[j]);
                const double x = a[0] - b[0], y = a[1] - b[1], length = x * x + y * y;
                const size_t shorter = split ? std::min(j - i, outer.size() - (j - i)) : 0;
                if (length == 0 || length > best || (length == best && shorter <= balance) ||
                    (split && shorter < 2) || !InSector(outer, i, b) || !InSector(target, j, a)) {
                    continue;
                }
                if (Visible(a, b, outer, holes)) {
                    best    = length;
                    balance = shorter;
                    choice  = {i, j};
                }
            }
        }
        if (!std::isfinite(best)) {
            throw std::domain_error("No interior chord across the face bridge");
        }

        return choice;
    }

private:

    /**
     * @brief Point coordinates in model space.
     */
    std::span<const glm::dvec3> points_;

    /**
     * @brief Axis.
     */
    int axis_;

    /**
     * @brief Sign.
     */
    int sign_;
};
}

/**
 * @brief Splits the bridges.
 * @param points Points in model coordinates.
 * @param outline Outline.
 * @param holes Holes.
 * @param normal Normal direction in model space.
 * @return Split bridges.
 */
std::vector<Contour> SplitBridges(
    std::span<const glm::dvec3> points,
    Contour                     outline,
    std::vector<Contour>        holes,
    const glm::dvec3&           normal) {
    Region region(points, normal);
    while (!holes.empty()) {
        const auto [i, j] = region.Connect(outline, holes, 0, outline.size());
        auto& hole        = holes.back();
        std::rotate(hole.begin(), hole.begin() + j, hole.end());
        hole.push_back(hole.front());
        hole.push_back(outline[i]);
        outline.insert(outline.begin() + i + 1, hole.begin(), hole.end());
        holes.pop_back();
    }
    std::vector<Contour> faces;
    faces.push_back(std::move(outline));
    std::unordered_map<unsigned, size_t> seen;
    for (size_t f = 0; f < faces.size();) {
        auto& ring = faces[f];
        seen.clear();
        size_t end = 0;
        for (; end < ring.size(); ++end) {
            if (!seen.emplace(ring[end], end).second) {
                break;
            }
        }
        if (end == ring.size()) {
            ++f;
            continue;
        }

        /*
         * Put the two visits to the repeated vertex on opposite sides of the cut.
         * Both occurrences of the existing support edge become ordinary halfedges.
         */
        const size_t start = seen.at(ring[end]);
        std::rotate(ring.begin(), ring.begin() + start, ring.end());
        const auto [i, j] = region.Connect(ring, holes, 1, end - start);
        Contour other(ring.begin() + i, ring.begin() + j + 1);
        ring.erase(ring.begin() + i + 1, ring.begin() + j);
        faces.push_back(std::move(other));
    }

    return faces;
}
}
