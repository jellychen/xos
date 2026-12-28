/**
 * @file surface.cc
 * @brief Queries posed hits and unambiguous rest-space triangle correspondences.
 */

#include "surface.h"

#include "base/math/nearest.h"
#include "soup/tess/triangulator.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::TS::Rig::Detail {

namespace {

/**
 * @brief Converts a closest point on a nondegenerate triangle into convex coordinates.
 * @param point Projected surface location.
 * @param ids Source triangle.
 * @param points Source positions.
 * @return Three normalized source terms.
 */
std::array<Source, 3> Coordinates(
    const glm::dvec3&              point,
    const std::array<uint32_t, 3>& ids,
    std::span<const glm::vec3>     points) {
    const glm::dvec3 a = points[ids[0]], b = points[ids[1]], c = points[ids[2]];
    const auto       normal = glm::cross(b - a, c - a);
    const auto       area   = glm::dot(normal, normal);

    /*
     * Clamp only the small negative residues left after projecting onto a boundary edge.
     */
    const double u   = std::max(0.0, glm::dot(glm::cross(b - point, c - point), normal) / area);
    const double v   = std::max(0.0, glm::dot(glm::cross(c - point, a - point), normal) / area);
    const double w   = std::max(0.0, glm::dot(glm::cross(a - point, b - point), normal) / area);
    const double sum = u + v + w;
    return {
        {{ids[0], u / sum}, {ids[1], v / sum}, {ids[2], w / sum}}
    };
}

}

/**
 * @brief Indexes the checked rendering triangles without changing the mesh.
 * @param mesh Frozen mesh retained by the caller.
 * @return True for complete triangulation.
 */
bool SurfaceIndex::Build(const Soup& mesh) {
    SoupTrianglesIndicesContainer tessellation;
    if (!SoupTriangulator::PerformReadOnly(
            &mesh, &tessellation, true, TriangulationMode::CHECKED)) {
        return false;
    }
    const auto& indices = tessellation.Indices();
    points_             = mesh.Vertices().View();
    triangles_.resize(indices.Count() / 3);
    normals_.assign(points_.size(), glm::dvec3(0));
    std::vector<XOS::TS::Detail::Bounds> boxes(triangles_.size());
    for (size_t i = 0; i < triangles_.size(); ++i) {
        auto& ids = triangles_[i];
        std::copy_n(indices.Data() + i * 3, 3, ids.begin());
        const glm::dvec3 a = points_[ids[0]], b = points_[ids[1]], c = points_[ids[2]];
        const auto       normal = glm::normalize(glm::cross(b - a, c - a));
        for (auto vertex : ids) {
            normals_[vertex] += normal;
            boxes[i].Extend(glm::dvec3(points_[vertex]));
        }
    }
    for (auto& n : normals_) {
        if (glm::dot(n, n) > 0) {
            n = glm::normalize(n);
        }
    }
    tree_.Build(boxes);
    return !triangles_.empty();
}

/**
 * @brief Finds the earliest nonnegative two-sided triangle intersection.
 * @param origin Ray origin.
 * @param direction Ray vector.
 * @param limit Maximum parameter, shortened on hits.
 * @param skip Vertex whose incident faces are excluded.
 * @return Nearest triangle index or UINT32_MAX.
 */
uint32_t SurfaceIndex::Ray(
    const glm::dvec3& origin,
    const glm::dvec3& direction,
    double&           limit,
    uint32_t          skip) const {
    uint32_t best = UINT32_MAX;
    tree_.Search(
        limit,
        [&](const auto& box) { return box.Entry(origin, direction); },
        [&](uint32_t face) {
            const auto [i, j, k] = triangles_[face];
            if (i == skip || j == skip || k == skip) {
                return;
            }

            /*
             * Keep the parameterization of the input ray so segments can use a unit limit.
             */
            const glm::dvec3 a = points_[i], ab = glm::dvec3(points_[j]) - a;
            const glm::dvec3 ac          = glm::dvec3(points_[k]) - a;
            const auto       h           = glm::cross(direction, ac);
            const double     determinant = glm::dot(ab, h);
            if (determinant == 0) {
                return;
            }
            const auto   offset = origin - a, q = glm::cross(offset, ab);
            const double u = glm::dot(offset, h) / determinant;
            const double v = glm::dot(direction, q) / determinant;
            const double t = glm::dot(ac, q) / determinant;
            if (u >= 0 && v >= 0 && u + v <= 1 && t >= 0 &&
                (t < limit || (t == limit && face < best))) {
                limit = t;
                best  = face;
            }
        });
    return best;
}

/**
 * @brief Filters triangle-local minima that are not minima on the source surface.
 * @param point Query in rest coordinates.
 * @param face Triangle whose closest point differs from the best hit.
 * @param hit Candidate location.
 * @param tolerance Coordinate roundoff, independent of user ambiguity limits.
 * @return False when a shared edge or vertex leads directly to a closer point.
 */
bool SurfaceIndex::IsLocalMinimum(
    const glm::dvec3& point,
    uint32_t          face,
    const glm::dvec3& hit,
    double            tolerance) const {
    const auto&  triangle = triangles_[face];
    const double distance = Math::Nearest::Squared(hit - point);
    double       radius   = tolerance * tolerance;
    bool         minimum  = true;
    tree_.Search(
        radius,
        [&](const auto& box) { return box.DistanceSquared(hit); },
        [&](uint32_t neighbor) {
            if (!minimum || neighbor == face) {
                return;
            }

            /*
             * Require the candidate to lie on the common topological feature. Two
             * different minima inside adjacent triangles can still be a genuine tie.
             */
            const auto&             ids = triangles_[neighbor];
            std::array<uint32_t, 3> shared{};
            size_t                  count = 0;
            for (const auto v : ids) {
                if (std::ranges::find(triangle, v) != triangle.end()) {
                    shared[count++] = v;
                }
            }
            if (!count) {
                return;
            }
            const auto joint =
                Math::Nearest::OnSegment(hit, points_[shared[0]], points_[shared[count - 1]]);
            if (Math::Nearest::Squared(joint - hit) > radius) {
                return;
            }
            const auto other =
                Math::Nearest::OnTriangle(point, points_[ids[0]], points_[ids[1]], points_[ids[2]]);
            if (Math::Nearest::Squared(other - hit) > radius &&
                Math::Nearest::Squared(other - point) < distance) {
                minimum = false;
            }
        });
    return minimum;
}

/**
 * @brief Finds the nearest location first, then rejects competing surface sheets.
 * @param target Destination coordinates and normals.
 * @param limits Projection limits in mesh units.
 * @param map Temporary correspondence stream.
 * @return Failure with the first unresolved point, or a complete distance summary.
 */
Result SurfaceIndex::Project(const SurfaceIndex& target, const Projection& limits, VertexMap& map)
    const {
    if (!std::isfinite(limits.max_distance_) || limits.max_distance_ < 0 ||
        !std::isfinite(limits.ambiguity_) || limits.ambiguity_ < 0 ||
        !(limits.min_alignment_ >= -1 && limits.min_alignment_ <= 1)) {
        return {Status::INVALID};
    }

    Result report;
    for (uint32_t vertex = 0; vertex < target.points_.size(); ++vertex) {
        const glm::dvec3 point   = target.points_[vertex];
        const auto       score   = [&](const auto& box) { return box.DistanceSquared(point); };
        const auto       nearest = [&](uint32_t index) {
            const auto& t = triangles_[index];
            return Math::Nearest::OnTriangle(point, points_[t[0]], points_[t[1]], points_[t[2]]);
        };
        double     limit = std::numeric_limits<double>::infinity();
        uint32_t   best  = UINT32_MAX;
        glm::dvec3 hit(0);
        tree_.Search(limit, score, [&](uint32_t index) {
            const auto closest = nearest(index);
            const auto square  = Math::Nearest::Squared(closest - point);
            if (square < limit || (square == limit && index < best)) {
                hit   = closest;
                best  = index;
                limit = square;
            }
        });
        const double distance = std::sqrt(limit);
        if (best == UINT32_MAX || distance > limits.max_distance_) {
            return {Status::NO_MATCH, vertex, distance};
        }

        /*
         * Coincident hits along a shared edge are one location. A second sheet, even
         * facing the other way, is a reason to request explicit correspondence.
         */
        const auto&      t = triangles_[best];
        const glm::dvec3 a = points_[t[0]], b = points_[t[1]], c = points_[t[2]];
        const double     epsilon = 64 * std::numeric_limits<double>::epsilon() *
                               std::max({glm::length(a), glm::length(b), glm::length(c), distance});
        const double range = distance + std::max(epsilon, limits.ambiguity_);
        limit              = range * range;
        bool   ambiguous   = false;
        double alignment   = -2;
        tree_.Search(limit, score, [&](uint32_t other) {
            if (ambiguous) {
                return;
            }
            const auto q = nearest(other);
            if (Math::Nearest::Squared(q - point) > limit) {
                return;
            }
            if (Math::Nearest::Squared(hit - q) > epsilon * epsilon) {
                ambiguous = IsLocalMinimum(point, other, q, epsilon);
                return;
            }
            const auto&      ids = triangles_[other];
            const glm::dvec3 p = points_[ids[0]], r = points_[ids[1]], s = points_[ids[2]];
            const auto       n = glm::normalize(glm::cross(r - p, s - p));
            alignment          = std::max(alignment, glm::dot(n, target.normals_[vertex]));
        });
        if (ambiguous) {
            return {Status::AMBIGUOUS, vertex, distance};
        }
        if (alignment < limits.min_alignment_ ||
            glm::dot(target.normals_[vertex], target.normals_[vertex]) == 0) {
            return {Status::NO_MATCH, vertex, distance};
        }
        if (!map.Blend(Coordinates(hit, t, points_))) {
            return {Status::MAPPING_REQUIRED, vertex};
        }
        report.distance_ = std::max(report.distance_, distance);
    }
    return report;
}

}
