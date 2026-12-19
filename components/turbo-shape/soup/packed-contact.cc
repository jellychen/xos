/**
 * @file packed-contact.cc
 * @brief Detects foldovers and self contact using the modeling triangulation.
 */

#include "packed-contact.h"

#include "base/math/spatial/aabb/box-tree.h"
#include "base/math/spatial/triangle-contact.h"
#include "base/parallel/parallel.h"
#include "tessellation/quad-split.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace XOS::TS::Detail {

namespace {

/**
 * @brief Packed triangle retaining which edges belong to the original face.
 */
struct Triangle {
    /**
     * @brief Three position indices in winding order.
     */
    std::array<uint32_t, 3> vertices_;

    /**
     * @brief Original polygon index.
     */
    uint32_t owner_;

    /**
     * @brief Each set bit represents an original edge opposite that corner.
     */
    unsigned edges_;
};

/**
 * @brief Reuses the surface contact predicate without constructing a halfedge mesh.
 * @param points Validated coordinates.
 * @param indices Packed indices with quads before triangles.
 * @param quads Number of leading quads.
 * @param decomposition Optional ordered triangle stream using the checked diagonals.
 * @param hits Optional per-face flags for local projection retries.
 * @param flipOpposed Test the alternate split of strongly twisted quad rings.
 * @return True if triangles only touch at their intended common boundary.
 */
bool CheckContacts(
    std::span<const glm::vec3> points,
    std::span<const uint32_t>  indices,
    size_t                     quads,
    std::vector<uint32_t>*     decomposition,
    std::span<unsigned char>   hits,
    bool                       flipOpposed) {
    if (quads > indices.size() / 4 || (indices.size() - 4 * quads) % 3 || indices.empty()) {
        return false;
    }
    const size_t faces = quads + (indices.size() - 4 * quads) / 3;
    if (decomposition) {
        decomposition->resize(3 * (faces + quads));
    }
    const auto          triangles = std::make_unique_for_overwrite<Triangle[]>(faces + quads);
    std::vector<Bounds> boxes(faces + quads);
    std::atomic<bool>   valid    = true;
    const auto          position = [points](uint32_t i) { return glm::dvec3(points[i]); };
    Base::ParallelFor(faces, 1024, [&](size_t i) {
        const auto emit = [&](size_t index, const uint32_t* ids, unsigned edges) {
            triangles[index] = {
                {ids[0], ids[1], ids[2]},
                uint32_t(i), edges
            };
            if (decomposition) {
                std::copy_n(ids, 3, decomposition->data() + 3 * index);
            }
            const auto a = position(ids[0]), b = position(ids[1]), c = position(ids[2]);
            boxes[index] = {glm::min(a, glm::min(b, c)), glm::max(a, glm::max(b, c))};
        };
        if (i >= quads) {
            emit(i + quads, indices.data() + 3 * i + quads, 7);
            return;
        }
        const auto* loop = indices.data() + 4 * i;
        uint32_t    split[6];
        if (XOS::TS::Detail::SplitQuad(
                points[loop[0]], points[loop[1]], points[loop[2]], points[loop[3]], loop, split) !=
            6) {
            if (!hits.empty()) {
                hits[i] = 1;
            }
            valid.store(false, std::memory_order_relaxed);
            return;
        }
        bool direct = split[2] == loop[2];
        if (flipOpposed) {
            const auto normal = [&](const uint32_t* f) {
                return glm::cross(points[f[1]] - points[f[0]], points[f[2]] - points[f[0]]);
            };
            if (glm::dot(normal(split), normal(split + 3)) < 0) {
                direct   = !direct;
                split[2] = direct ? loop[2] : loop[3];
                split[3] = direct ? loop[0] : loop[1];
            }
        }
        emit(2 * i, split, direct ? 5 : 6);
        emit(2 * i + 1, split + 3, direct ? 3 : 5);
    });
    if (!valid.load(std::memory_order_relaxed)) {
        return false;
    }
    BoxTree tree;
    tree.BuildForOverlap(boxes);
    Base::ParallelFor(tree.PairQueryCount(), 32, [&](size_t query) {
        if (!hits.empty() || valid.load(std::memory_order_relaxed)) {
            tree.OverlapPairs(boxes, query, [&](uint32_t a, uint32_t b) {
                if (XOS::TS::Detail::TriangleContact::InvalidContact(
                        triangles[a], triangles[b], position)) {
                    if (!hits.empty()) {
                        for (auto id : {triangles[a].owner_, triangles[b].owner_}) {
                            std::atomic_ref<unsigned char>(hits[id]).store(
                                1, std::memory_order_relaxed);
                        }
                    }
                    valid.store(false, std::memory_order_relaxed);
                }
            });
        }
    });
    return valid.load(std::memory_order_relaxed);
}

}

/**
 * @brief Short-circuits on contact when only acceptance is requested.
 * @param points Read-only coordinate buffer.
 * @param indices Polygon indices with quads before triangles.
 * @param quads Number of leading quadrilaterals.
 * @param decomposition Optional tessellation result.
 * @return True on complete acceptance.
 */
bool EmbeddedPolygons(
    std::span<const glm::vec3> points,
    std::span<const uint32_t>  indices,
    size_t                     quads,
    std::vector<uint32_t>*     decomposition) {
    return CheckContacts(points, indices, quads, decomposition, {}, false);
}

/**
 * @brief Marks conflicting quadrilaterals after a move and before publication.
 * @param points Proposed vertex positions.
 * @param indices Packed quadrilateral rings.
 * @param hits One output byte per face.
 * @param flipOpposed Switch the diagonal if its two triangles have opposing normals.
 * @return True when no contact was found.
 */
bool MarkQuadContacts(
    std::span<const glm::vec3> points,
    std::span<const uint32_t>  indices,
    std::span<unsigned char>   hits,
    bool                       flipOpposed) {
    std::fill(hits.begin(), hits.end(), 0);
    return !hits.empty() && indices.size() % 4 == 0 && indices.size() / 4 == hits.size() &&
           CheckContacts(points, indices, hits.size(), nullptr, hits, flipOpposed);
}

}
