/**
 * @file mesh.cc
 * @brief Checks the final packed representation after coordinate conversion.
 */

#include "mesh.h"

#include "soup/packed-contact.h"

#include <algorithm>
#include <numeric>

#include <glm/geometric.hpp>

namespace XOS::TS::Skin::Detail {

/**
 * @brief Binds all polygon buffers to the same candidate arena.
 * @param memory Borrowed allocator that outlives the candidate.
 */
Mesh::Mesh(std::pmr::memory_resource* memory)
    : points_(memory), quads_(memory), triangles_(memory) {
}

namespace {

/**
 * @brief Rejects collapsed corners and spatial folds with opposed normals on both diagonals.
 * @param points Validated Soup positions.
 * @param ids Validated packed quadrilateral indices.
 * @return True when each corner has area and at least one split has compatible winding.
 */
bool RegularQuads(std::span<const glm::vec3> points, std::span<const uint32_t> ids) {
    for (size_t i = 0; i < ids.size(); i += 4) {
        /*
         * Compute in double after float storage so that the test matches the actual mesh.
         */
        const glm::dvec3 a(points[ids[i]]), b(points[ids[i + 1]]), c(points[ids[i + 2]]),
            d(points[ids[i + 3]]);
        const auto abc = glm::cross(b - a, c - a), acd = glm::cross(c - a, d - a);
        const auto abd = glm::cross(b - a, d - a), bcd = glm::cross(c - b, d - b);
        if (glm::dot(abc, abc) == 0 || glm::dot(acd, acd) == 0 || glm::dot(abd, abd) == 0 ||
            glm::dot(bcd, bcd) == 0 || (glm::dot(abc, acd) < 0 && glm::dot(abd, bcd) < 0)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Counts connected closed shells after grid fusion using path compression.
 * @param count Number of packed vertices.
 * @param ids Validated four-corner loops from the reconstruction.
 * @return Number of connected components in the extracted surface.
 */
size_t Shells(size_t count, std::span<const uint32_t> ids) {
    /*
     * Join three edges per quad. The fourth would already be within one set.
     */
    std::vector<uint32_t> parent(count);
    std::iota(parent.begin(), parent.end(), 0u);
    const auto root = [&](uint32_t i) {
        while (parent[i] != i) {
            parent[i] = parent[parent[i]];
            i         = parent[i];
        }
        return i;
    };
    for (size_t i = 0; i < ids.size(); i += 4) {
        const auto first = root(ids[i]);
        for (size_t j = 1; j < 4; ++j) {
            const auto next = root(ids[i + j]);
            if (next != first) {
                parent[next] = first;
                --count;
            }
        }
    }
    return count;
}

}

/**
 * @brief Checks vertex links, directed edge incidence, degeneracy and nonlocal contact.
 * @param network Input component and cycle counts.
 * @param fused Allow components to merge during reconstruction.
 * @return An independent Soup only when both topology and geometry checks pass.
 */
std::shared_ptr<Soup> Mesh::Publish(const Network& network, bool fused) const {
    /*
     * Only the final packed buffers escape the arena. Face offsets are implicit.
     */
    const auto quads     = quads_.size() / 4;
    const auto triangles = triangles_.size() / 3;
    if (points_.empty() || quads + triangles == 0) {
        return {};
    }
    auto result = std::make_shared<Soup>(
        points_.size(), 0, 0, 0, 0, quads_.size() + triangles_.size(), 0, quads + triangles, 0);
    auto positions = result->Vertices().View();
    auto degrees   = result->FacesVerticesCount().View();
    auto indices   = result->FacesIndices().View();
    std::copy(points_.begin(), points_.end(), positions.begin());
    std::fill_n(degrees.begin(), quads, 4u);
    std::fill(degrees.begin() + quads, degrees.end(), 3u);
    auto tail = std::copy(quads_.begin(), quads_.end(), indices.begin());
    std::copy(triangles_.begin(), triangles_.end(), tail);

    /*
     * Validate the exact coordinates returned to callers, including any float collapses.
     */
    if (!result->IsManifoldSurface(true) || !RegularQuads(positions, quads_)) {
        return {};
    }

    /*
     * The boundary of a thickened graph has Euler characteristic 2(V-E).
     * After fusion recompute shell count so joining components cannot conceal a lost handle.
     */
    const auto    shells = fused ? Shells(positions.size(), quads_) : network.components_;
    const int64_t euler =
        int64_t(positions.size()) + int64_t(degrees.size()) - int64_t(indices.size() / 2);
    const auto&   graph = network.graph_;
    const int64_t cycles =
        int64_t(network.components_) + int64_t(graph.edges_.size()) - int64_t(graph.nodes_.size());
    if (shells > network.components_ || euler != 2 * (int64_t(shells) - cycles) ||
        !XOS::TS::Detail::EmbeddedPolygons(positions, indices, quads)) {
        return {};
    }
    return result;
}

}
