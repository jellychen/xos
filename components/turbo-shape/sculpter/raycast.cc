/**
 * @file raycast.cc
 * @brief Picks the closest visible surface through the versioned sculpt hierarchy.
 */

#include "sculpter.h"

#include "tessellation/tess.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::TS::Sculpter {

/**
 * @brief Intersects both sides while preserving the normal from the input winding.
 * @param origin Ray origin in the mesh frame.
 * @param direction Finite, nonzero ray direction.
 * @return Closest hit at nonnegative distance. Ties prefer the smaller face handle.
 */
std::optional<RayHit> Session::Raycast(const glm::dvec3& origin, const glm::dvec3& direction)
    const {
    if (!IsCurrent() || !Detail::IsFinite(origin) || !Detail::IsFinite(direction)) {
        return {};
    }

    /*
     * Normalize after scaling, including rays with extremely small components.
     * A hit lies within one face diameter of the face's representative vertex.
     * Query the corresponding infinite cylinder, then reject hits behind the eye.
     */
    const auto   absolute = glm::abs(direction);
    const double scale    = std::max({absolute.x, absolute.y, absolute.z});
    if (!(scale > 0.0)) {
        return {};
    }
    const auto   ray  = glm::normalize(direction / scale);
    const auto&  mesh = *(preview_ ? preview_ : current_);
    const auto&  tree = *(preview_ ? tree_ : published_tree_);
    const double reach =
        std::nextafter(2 * tree.MidpointReach(), std::numeric_limits<double>::infinity());
    std::vector<Detail::VertexTree::Candidate> candidates;
    std::vector<size_t>                        visited;
    tree.Gather(mesh, {&origin, 1}, reach, {&ray, 1}, candidates, visited);

    /*
     * Only the representative vertex tests each polygon. Double precision
     * keeps the edge tests independent of the configured coordinate type.
     */
    std::optional<RayHit> result;
    const auto            intersect =
        [&](Surface::Face face, const glm::dvec3& a, const glm::dvec3& b, const glm::dvec3& c) {
            const auto   u = b - a, v = c - a, s = origin - a;
            const auto   p   = glm::cross(ray, v);
            const double det = glm::dot(u, p);
            if (det == 0.0) {
                return;
            }
            const auto       q          = glm::cross(s, u);
            const double     x          = glm::dot(s, p) / det;
            const double     y          = glm::dot(ray, q) / det;
            constexpr double kTolerance = 16 * std::numeric_limits<double>::epsilon();
            if (!(x >= -kTolerance && y >= -kTolerance && x + y <= 1.0 + kTolerance)) {
                return;
            }
            const double distance = glm::dot(v, q) / det;
            if (!(distance >= 0.0) || !std::isfinite(distance) ||
                (result && (distance > result->distance_ ||
                            (distance == result->distance_ && !(face < result->face_))))) {
                return;
            }
            const auto normal = glm::normalize(glm::cross(u, v));
            if (Detail::IsFinite(normal)) {
                result = RayHit{a + u * x + v * y, normal, distance, face};
            }
        };

    /*
     * Triangles need no buffers. Concave faces use the kernel's polygon
     * tessellation with local coordinates to keep translated input precise.
     */
    std::vector<glm::dvec3> points;
    std::vector<float>      local;
    std::vector<unsigned>   indices;
    for (const auto& candidate : candidates) {
        for (const auto face : mesh.Faces(candidate.first)) {
            const auto side = mesh.GetHalfedge(face);
            if (mesh.ToVertex(side) != candidate.first) {
                continue;
            }
            const auto a      = Detail::Position(mesh, candidate.first);
            const auto second = mesh.NextHalfedge(side), last = mesh.PrevHalfedge(side);
            if (mesh.NextHalfedge(second) == last) {
                intersect(
                    face,
                    a,
                    Detail::Position(mesh, mesh.ToVertex(second)),
                    Detail::Position(mesh, mesh.ToVertex(last)));
                continue;
            }

            points.clear();
            local.clear();
            indices.clear();
            for (const auto vertex : mesh.Vertices(face)) {
                const auto point = Detail::Position(mesh, vertex);
                indices.push_back(static_cast<unsigned>(points.size()));
                points.push_back(point);
                for (int axis = 0; axis < 3; ++axis) {
                    local.push_back(static_cast<float>(point[axis] - a[axis]));
                }
            }
            Tess tess(local.data());
            tess.Subdivision(indices.data(), indices.size());
            for (const auto& triangle : tess.Triangles()) {
                intersect(face, points[triangle[0]], points[triangle[1]], points[triangle[2]]);
            }
        }
    }
    return result;
}

}
