/**
 * @file adjacency.cc
 * @brief Queries loops and neighboring features directly from a validated body snapshot.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "body.h"

#include <algorithm>

namespace XOS::TS::Solid {

/**
 * @brief Returns the exact topology sizes for the current snapshot.
 * @return Number of faces, edges and vertices, all zero for an empty body.
 */
TopologyCounts Body::Counts() const noexcept {
    const auto& shell = Shell();
    return {shell.faces_.size(), shell.edges_.size(), shell.vertices_.size()};
}

/**
 * @brief Borrows the complete list of oriented loops for a face.
 * @param face Snapshot-local face index.
 * @return Exterior followed by holes, empty on an out-of-range index.
 */
std::span<const Loop> Body::FaceLoops(std::size_t face) const noexcept {
    const auto& shell = Shell();
    if (face >= shell.faces_.size()) {
        return {};
    }
    const auto& f = shell.faces_[face];
    return std::span(shell.loops_).subspan(f.first_, f.size_);
}

/**
 * @brief Resolves both endpoints using the stored positive edge direction.
 * @param edge Snapshot-local edge index.
 * @return Ordered vertex pair, empty on an out-of-range index.
 */
std::optional<glm::uvec2> Body::EdgeVertices(std::size_t edge) const noexcept {
    const auto& shell = Shell();
    if (edge >= shell.edges_.size()) {
        return std::nullopt;
    }
    const auto pair = shell.edges_[edge];
    return glm::uvec2{shell.uses_[pair.x].vertex_, shell.uses_[pair.y].vertex_};
}

/**
 * @brief Finds both faces in the edge's use order.
 * @param edge Snapshot-local edge index.
 * @return Forward and reverse faces, empty on an out-of-range index.
 */
std::optional<glm::uvec2> Body::EdgeFaces(std::size_t edge) const noexcept {
    const auto& shell = Shell();
    if (edge >= shell.edges_.size()) {
        return std::nullopt;
    }
    const auto pair = shell.edges_[edge];
    return glm::uvec2{
        shell.loops_[shell.uses_[pair.x].loop_].face_,
        shell.loops_[shell.uses_[pair.y].loop_].face_};
}

/**
 * @brief Borrows the edge uses of a loop in order of traversal.
 * @param loop Snapshot-local loop index.
 * @return Directed uses or an empty span for an unknown loop.
 */
std::span<const EdgeUse> Body::LoopEdges(std::size_t loop) const noexcept {
    const auto& shell = Shell();
    if (loop >= shell.loops_.size()) {
        return {};
    }
    const auto& ring = shell.loops_[loop];
    return std::span(shell.uses_).subspan(ring.first_, ring.size_);
}

/**
 * @brief Walks every unique edge of a face in loop order, preserving orientation.
 * @details A validated planar face cannot use an edge twice. Its loops occupy one contiguous
 * range of edge uses, so a feature query needs no deduplication or allocation.
 * @param face Snapshot-local face index.
 * @return Directed uses with the exterior first, empty for an unknown face.
 */
std::span<const EdgeUse> Body::FaceEdges(std::size_t face) const noexcept {
    const auto loops = FaceLoops(face);
    if (loops.empty()) {
        return {};
    }
    const auto first = loops.front().first_;
    const auto end   = loops.back().first_ + loops.back().size_;
    return std::span(Shell().uses_).subspan(first, end - first);
}

/**
 * @brief Collects all incident edge numbers, suppressing repeated uses across loops.
 * @param face Native face number.
 * @return Distinct edge numbers in ascending order.
 */
std::vector<std::uint32_t> Body::FaceEdgeIndices(std::size_t face) const {
    const auto                 uses = FaceEdges(face);
    std::vector<std::uint32_t> edges;
    edges.reserve(uses.size());
    for (const auto& use : uses) {
        edges.push_back(use.edge_);
    }
    std::sort(edges.begin(), edges.end());
    edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
    return edges;
}

/**
 * @brief Collects adjacent faces directly through twins, including inner trim loops.
 * @param face Native face index.
 * @return Sorted unique neighbours.
 */
std::vector<std::uint32_t> Body::FaceNeighbours(std::size_t face) const {
    const auto&                shell = Shell();
    const auto                 edges = FaceEdges(face);
    std::vector<std::uint32_t> result;
    result.reserve(edges.size());
    for (const auto& edge : edges) {
        const auto loop     = shell.uses_[edge.twin_].loop_;
        const auto adjacent = shell.loops_[loop].face_;
        if (adjacent != face) {
            result.push_back(adjacent);
        }
    }
    std::sort(result.begin(), result.end());
    result.erase(std::unique(result.begin(), result.end()), result.end());
    return result;
}

}
