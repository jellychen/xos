/**
 * @file junction.cc
 * @brief Grows a convex shell over branch rings and removes the port disks.
 */

#include "junction.h"

#include "soup/doctor/arena.h"

#include <algorithm>
#include <cmath>
#include <numeric>

#include <glm/geometric.hpp>

namespace XOS::TS::Skin::Detail {
namespace {

/**
 * @brief Retrieves the outward, area-weighted normal of one hull triangle.
 * @param points Node-relative ring positions.
 * @param face Oriented triangle indices.
 * @return Cross product with magnitude twice the triangle area.
 */
glm::dvec3 Normal(std::span<const glm::dvec3> points, glm::uvec3 face) {
    return glm::cross(points[face.y] - points[face.x], points[face.z] - points[face.x]);
}

/**
 * @brief Combines adjacent planar triangles only when the resulting quad is convex.
 * @param points Relative positions of the port corners.
 * @param a First outward triangle.
 * @param b Second outward triangle.
 * @param first Vertex offset in the destination mesh.
 * @param mesh Destination for a successful merge.
 * @return True if both triangles were consumed.
 */
bool Pair(
    std::span<const glm::dvec3> points,
    glm::uvec3                  a,
    glm::uvec3                  b,
    uint32_t                    first,
    Mesh&                       mesh) {
    /*
     * Match an opposing diagonal and test the two other corners against the same plane.
     */
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            if (a[i] != b[(j + 1) % 3] || a[(i + 1) % 3] != b[j]) {
                continue;
            }

            /*
             * Hull faces already agree at the original diagonal. Check the alternative split.
             */
            const auto n = Normal(points, a);
            const auto m = Normal(points, b);
            const auto u = a[i], v = b[(j + 2) % 3], w = a[(i + 1) % 3], x = a[(i + 2) % 3];
            if (glm::dot(n, m) < 0.999999 * glm::length(n) * glm::length(m) ||
                glm::dot(n, Normal(points, {u, v, x})) <= 0 ||
                glm::dot(n, Normal(points, {v, w, x})) <= 0) {
                return false;
            }
            mesh.quads_.insert(mesh.quads_.end(), {first + u, first + v, first + w, first + x});
            return true;
        }
    }
    return false;
}

/**
 * @brief Replaces the visible hull patch by an outward fan around one new vertex.
 * @param rings Relative coordinates including the new vertex.
 * @param i New point index.
 * @param epsilon Coplanarity tolerance in model units.
 * @param hull Oriented hull triangles to update in place.
 * @param horizon Reusable boundary edge workspace.
 * @return False if the new vertex cannot expose a usable boundary.
 */
bool Insert(
    std::span<const glm::dvec3>   rings,
    uint32_t                      i,
    double                        epsilon,
    std::pmr::vector<glm::uvec3>& hull,
    std::pmr::vector<glm::uvec2>& horizon) {
    horizon.clear();
    size_t kept = 0;
    for (auto face : hull) {
        const auto n = Normal(rings, face);
        if (glm::dot(n, rings[i] - rings[face.x]) <= epsilon * glm::length(n)) {
            hull[kept++] = face;
            continue;
        }

        /*
         * The interior of the removed patch cancels in reverse pairs.
         */
        for (int j = 0; j < 3; ++j) {
            const glm::uvec2 edge(face[j], face[(j + 1) % 3]);
            auto it = std::find(horizon.begin(), horizon.end(), glm::uvec2(edge.y, edge.x));
            if (it == horizon.end()) {
                horizon.push_back(edge);
            } else {
                *it = horizon.back();
                horizon.pop_back();
            }
        }
    }
    if (horizon.size() < 3) {
        return false;
    }
    hull.resize(kept);
    for (auto edge : horizon) {
        hull.emplace_back(edge, i);
    }
    return true;
}

}

/**
 * @brief Inserts each remaining port corner across the visible hull horizon.
 * @param rings Four relative positions per port, optionally extended by a rear tip.
 * @param source Joint center and radii used to close one-sided fans.
 * @param first Base mesh index for these positions.
 * @param mesh Staged polygon output.
 * @return True when all disks can be cut out and the hub contains its center.
 */
bool Join(std::pmr::vector<glm::dvec3>& rings, const Node& source, uint32_t first, Mesh& mesh) {
    /*
     * The first port is a supporting plane. Its four corners and the next apex
     * form a consistently wound pyramid, avoiding a general simplex search.
     */
    SoupDoctor::Detail::Arena    scratch;
    std::pmr::vector<glm::uvec3> hull(scratch.Resource());
    std::pmr::vector<glm::uvec2> horizon(scratch.Resource());
    hull.reserve(2 * rings.size());
    horizon.reserve(2 * rings.size());
    hull.insert(
        hull.end(),
        {
            {0, 1, 2},
            {0, 2, 3},
            {1, 0, 4},
            {2, 1, 4},
            {3, 2, 4},
            {0, 3, 4}
    });

    /*
     * Treat small signed distances as coplanar to preserve the four-corner disks.
     */
    const double epsilon = glm::length(rings.front()) * 1e-11;
    for (uint32_t i = 5; i < rings.size(); ++i) {
        if (!Insert(rings, i, epsilon, hull, horizon)) {
            return false;
        }
    }

    /*
     * A one-sided fan can leave the joint outside its collar hull. Extend the
     * hull opposite its centroid. The new segment to the centroid crosses
     * the joint, while the smaller half width keeps the tip strictly behind
     * every port plane. The tip belongs to the shell and opens no extra disk.
     */
    const auto ports        = rings.size() / 4;
    const auto missesCenter = [&](glm::uvec3 face) {
        const auto n = Normal(rings, face);
        return glm::dot(n, rings[face.x]) < -epsilon * glm::length(n);
    };
    if (std::any_of(hull.begin(), hull.end(), missesCenter)) {
        const auto   sum    = std::accumulate(rings.begin(), rings.end(), glm::dvec3(0));
        const double length = glm::length(sum);
        if (!(length > epsilon)) {
            return false;
        }
        const auto tip   = -sum * (std::min(source.radius_.x, source.radius_.y) / length);
        const auto index = uint32_t(rings.size());
        rings.push_back(tip);
        if (!Insert(rings, index, epsilon, hull, horizon)) {
            return false;
        }
        mesh.points_.emplace_back(source.position_ + tip);
    }

    /*
     * Each disk must account for exactly two hull facets. Strip these to leave
     * free boundary edges that will be paired with the swept walls.
     */
    std::pmr::vector<uint32_t> disks(ports, 0, scratch.Resource());
    size_t                     kept = 0;
    for (auto face : hull) {
        const auto n = Normal(rings, face);
        if (glm::dot(n, rings[face.x]) < -epsilon * glm::length(n)) {
            return false;
        }
        if (face.x / 4 < ports && face.x / 4 == face.y / 4 && face.x / 4 == face.z / 4) {
            ++disks[face.x / 4];
        } else {
            hull[kept++] = face;
        }
    }
    if (std::any_of(disks.begin(), disks.end(), [](uint32_t count) { return count != 2; })) {
        return false;
    }
    hull.resize(kept);
    while (!hull.empty()) {
        /*
         * A supporting ridge is retained unless both facets are nearly coplanar.
         */
        const auto face = hull.back();
        hull.pop_back();
        auto it = std::find_if(hull.begin(), hull.end(), [&](auto other) {
            return Pair(rings, face, other, first, mesh);
        });
        if (it == hull.end()) {
            mesh.triangles_.insert(
                mesh.triangles_.end(), {first + face.x, first + face.y, first + face.z});
        } else {
            *it = hull.back();
            hull.pop_back();
        }
    }
    return true;
}

}
