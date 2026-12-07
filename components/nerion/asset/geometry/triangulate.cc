/**
 * @file triangulate.cc
 * @brief Triangulates simple concave faces without changing their winding.
 */

#include "triangulate.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <stdexcept>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Return the signed doubled area of a triangle in the face's projection plane.
 * @param a First input for the check or comparison.
 * @param b Second input for the check or comparison.
 * @param c Third vertex of the triangle.
 * @return Signed two-dimensional area used to determine corner winding.
 */
double SignedArea(glm::dvec2 a, glm::dvec2 b, glm::dvec2 c) {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

}  // namespace

/**
 * @brief Append ear-clipped triangles, consuming the face indices and preserving winding.
 * @param face Polygon vertex IDs in their authored winding order.
 * @param vertices Vertex data referenced by the index or face list.
 * @param indices Indices addressing the corresponding vertex array.
 * @param useFbxOrder Start at the last corner and skip the adjacent ear after each clip.
 */
void Triangulate(
    std::vector<std::uint32_t>& face,
    const std::vector<Vertex>&  vertices,
    std::vector<std::uint32_t>& indices,
    bool                        useFbxOrder) {
    if (face.size() < 3) {
        throw std::invalid_argument("Polygon requires at least three vertices");
    }
    if (face.size() > 3 && face.front() == face.back()) {
        face.pop_back();
    }
    if (face.size() == 3) {
        indices.insert(indices.end(), face.begin(), face.end());
        return;
    }

    const auto point = [&](std::uint32_t index) {
        const auto& position = vertices[index].position_;
        return glm::dvec3{position.x_, position.y_, position.z_};
    };
    const auto origin = point(face.front());
    glm::dvec3 plane{};
    // Sum signed triangle areas in double precision to select the best-conditioned projection
    // plane.
    for (std::size_t i = 1; i + 1 < face.size(); ++i) {
        plane += glm::cross(point(face[i]) - origin, point(face[i + 1]) - origin);
    }
    const auto     axis = glm::abs(plane);
    const unsigned drop = axis.x >= axis.y && axis.x >= axis.z ? 0 : axis.y >= axis.z ? 1 : 2;
    if (axis[drop] == 0) {
        throw std::invalid_argument("Polygon has no projected area");
    }
    const auto project = [&](std::uint32_t index) {
        const auto relative = point(index) - origin;
        return glm::dvec2{relative[(drop + 1) % 3], relative[(drop + 2) % 3]};
    };
    const double winding = plane[drop] > 0 ? 1 : -1;
    // Three.js FBXLoader starts at the last corner. The resulting diagonal is visible when a
    // morph turns a planar quad into two differently oriented triangles.
    std::size_t start = useFbxOrder ? face.size() - 1 : 0;
    // Clip one empty convex ear at a time. A fan would cross the boundary of a concave face.
    while (face.size() > 3) {
        bool found = false;
        for (std::size_t step = 0; step < face.size(); ++step) {
            const auto i        = (start + step) % face.size();
            const auto previous = (i + face.size() - 1) % face.size();
            const auto next     = (i + 1) % face.size();
            const auto a        = project(face[previous]);
            const auto b        = project(face[i]);
            const auto c        = project(face[next]);
            if (winding * SignedArea(a, b, c) <= 0) {
                continue;
            }
            // A valid ear contains no remaining vertex. Count points on its boundary to avoid
            // overlapping triangles.
            bool blocked = false;
            for (std::size_t j = 0; j < face.size(); ++j) {
                if (j == previous || j == i || j == next) {
                    continue;
                }
                const auto p = project(face[j]);
                if (winding * SignedArea(a, b, p) >= 0 && winding * SignedArea(b, c, p) >= 0 &&
                    winding * SignedArea(c, a, p) >= 0) {
                    blocked = true;
                    break;
                }
            }
            if (!blocked) {
                indices.insert(indices.end(), {face[previous], face[i], face[next]});
                face.erase(face.begin() + static_cast<std::ptrdiff_t>(i));
                start = useFbxOrder ? (i + 1) % face.size() : 0;
                found = true;
                break;
            }
        }
        // Failure to remove any ear rules out further progress; report malformed input instead of
        // looping.
        if (!found) {
            throw std::invalid_argument("Polygon is self-intersecting or cannot be triangulated");
        }
    }
    indices.insert(indices.end(), face.begin(), face.end());
}

}  // namespace XOS::Nerion::Detail
