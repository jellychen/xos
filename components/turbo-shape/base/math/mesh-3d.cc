/**
 * @file mesh-3d.cc
 * @brief Mesh 3d for geometry primitives.
 */

#include "mesh-3d.h"

#include "base/parallel/parallel.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <span>
#include <vector>

namespace XOS::TS::Math {

namespace {

#ifndef TS_SERIAL
constexpr std::size_t kParallelSortThreshold = 4096;
#endif

/**
 * @brief Packs the two endpoint indices into one undirected edge identifier.
 * @param first First element or initial index.
 * @param second Second element or index.
 * @return Edge key.
 */
uint64_t EdgeKey(uint32_t first, uint32_t second) noexcept {
    const uint32_t low  = std::min(first, second);
    const uint32_t high = std::max(first, second);
    return (static_cast<uint64_t>(low) << 32u) | high;
}

/**
 * @brief Sorts the edges.
 * @param edges Edges participating in the operation.
 */
void SortEdges(std::span<uint64_t> edges) {
#ifndef TS_SERIAL
    if (edges.size() >= kParallelSortThreshold) {
        const size_t slices =
            std::min<size_t>(Base::Concurrency(), edges.size() / kParallelSortThreshold);
        const size_t width = (edges.size() + slices - 1) / slices;
        Base::ParallelFor(slices, 1, [edges, width](size_t slice) {
            const size_t start = slice * width;
            std::sort(edges.begin() + start, edges.begin() + std::min(start + width, edges.size()));
        });
        for (size_t stride = width; stride < edges.size(); stride *= 2) {
            for (size_t begin = 0; begin + stride < edges.size(); begin += 2 * stride) {
                std::inplace_merge(
                    edges.begin() + begin,
                    edges.begin() + begin + stride,
                    edges.begin() + std::min(begin + 2 * stride, edges.size()));
            }
        }

        return;
    }
#endif
    std::sort(edges.begin(), edges.end());
}

}

/**
 * @brief Checks whether the mesh3D contains no elements.
 * @return True when the active range is empty.
 */
bool Mesh3D::Empty() const {
    return vertices_.empty() || indices_.empty();
}

/**
 * @brief Discards the current contents.
 */
void Mesh3D::Clear() {
    vertices_.clear();
    indices_.clear();
    opacities_.clear();
    paints_.clear();
    corner_normals_.clear();
}

/**
 * @brief Counts the stored vertices.
 * @return Number of active vertices.
 */
uint32_t Mesh3D::VerticesCount() const {
    return vertices_.size();
}

/**
 * @brief Reports the number of indices.
 * @return Number of indices in the active range.
 */
uint32_t Mesh3D::IndicesCount() const {
    return indices_.size();
}

/**
 * @brief Checks whether the incident elements form a single connected fan.
 * @return True if the incident elements form one connected fan.
 */
bool Mesh3D::IsManifold() const {
    if (vertices_.empty() || indices_.empty() || indices_.size() % 3 != 0) {
        return false;
    }

    /*
     * Scan use sequential memory instead of hash-table pointer chasing.
     */
    std::vector<uint64_t> edges(indices_.size());
    for (std::size_t offset = 0; offset < indices_.size(); offset += 3) {
        const uint32_t first  = indices_[offset];
        const uint32_t second = indices_[offset + 1];
        const uint32_t third  = indices_[offset + 2];
        if (first >= vertices_.size() || second >= vertices_.size() || third >= vertices_.size() ||
            first == second || second == third || third == first) {
            return false;
        }

        edges[offset]     = EdgeKey(first, second);
        edges[offset + 1] = EdgeKey(second, third);
        edges[offset + 2] = EdgeKey(third, first);
    }

    if (vertices_.size() > edges.size()) {
        /*
         * Sparse index streams must not allocate a table for unreferenced vertices.
         */
        SortEdges(edges);
    } else {
        std::vector<std::size_t> offsets(vertices_.size() + 1U, 0U);
        for (uint64_t edge : edges) {
            ++offsets[edge >> 32U];
        }
        std::partial_sum(offsets.begin(), offsets.end(), offsets.begin());

        /*
         * Rebuild into each lower-endpoint bucket without changing source mesh storage.
         */
        for (std::size_t face = 0; face < indices_.size(); face += 3U) {
            for (std::size_t side = 0; side < 3U; ++side) {
                const uint64_t key =
                    EdgeKey(indices_[face + side], indices_[face + (side + 1U) % 3U]);
                edges[--offsets[key >> 32U]] = key;
            }
        }

        for (std::size_t vertex = 0; vertex < vertices_.size(); ++vertex) {
            std::sort(edges.begin() + offsets[vertex], edges.begin() + offsets[vertex + 1U]);
        }
    }
    std::size_t sharedCount = 1;
    for (std::size_t index = 1; index < edges.size(); ++index) {
        if (edges[index] != edges[index - 1]) {
            sharedCount = 1;
            continue;
        }
        if (++sharedCount > 2) {
            return false;
        }
    }

    return true;
}

}
