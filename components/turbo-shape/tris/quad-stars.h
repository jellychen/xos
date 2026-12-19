/**
 * @file quad-stars.h
 * @brief Shares local adjacency and geometric acceptance tests across grid cleanup operations.
 */

#ifndef TS_TRIS_QUAD_STARS_H
#define TS_TRIS_QUAD_STARS_H

#include "quad-patch.h"

#include <algorithm>
#include <set>

namespace XOS::TS::Detail::Grid {

/**
 * @brief Indexes the provisional polygon complex between batches of local edits.
 */
struct GridStars {
    using Ring  = GridPatch::Ring;
    using Set   = GridPatch::Set;
    using Edges = std::vector<uint64_t>;
    using Pair  = std::array<Index, 2>;

    /**
     * @brief Editing target, vertex neighbors and incident faces in their original order.
     */
    GridPatch&        patch_;
    std::vector<Ring> neighbors_, fans_;

    /**
     * @brief Edge incidence with a missing second face for a border and missing first for excess
     * use.
     */
    std::unordered_map<uint64_t, Pair> sides_;
    std::vector<unsigned char>         border_;

    /**
     * @brief Creates reusable arrays for an island.
     * @param patch Target edited in discrete batches.
     */
    explicit GridStars(GridPatch& patch) : patch_(patch) {
    }

    /**
     * @brief Rebuilds the edge and vertex indices in face order.
     */
    void Build();

    /**
     * @brief Returns edges with two incident cells.
     * @return Lexicographically sorted packed pairs.
     */
    [[nodiscard]] Edges Interior() const;

    /**
     * @brief Checks whether two vertices are directly connected.
     * @param a First vertex.
     * @param b Second vertex.
     * @return True for a side of any cell.
     */
    [[nodiscard]] bool Linked(Index a, Index b) const {
        return sides_.contains(Key(a, b));
    }

    /**
     * @brief Returns a winding-independent face key for a simple polygon.
     * @param row Polygon indices.
     * @return Lexicographically minimal traversal.
     */
    [[nodiscard]] static Ring Canonical(Ring row);

    /**
     * @brief Finds the offset of a vertex on a face.
     * @param row Polygon corners.
     * @param v Vertex index.
     * @return Corner index or ring size.
     */
    [[nodiscard]] static size_t Offset(const Ring& row, Index v) {
        return std::find(row.begin(), row.end(), v) - row.begin();
    }

    /**
     * @brief Computes an oriented area vector by triangle fan accumulation.
     * @param row Face corners.
     * @return Twice the vector area.
     */
    [[nodiscard]] Vec Normal(const Ring& row) const;

    /**
     * @brief Scores polygon corners by the negative mean absolute cosine.
     * @param row Face corners.
     * @return Zero for right angles and negative for skewed corners.
     */
    [[nodiscard]] double Quality(const Ring& row) const;

    /**
     * @brief Checks for a simple polygon with the specified number of vertices.
     * @param row Face corners.
     * @param count Required number.
     * @return True when all corners are distinct.
     */
    [[nodiscard]] static bool Simple(const Ring& row, size_t count);

    /**
     * @brief Orders a closed face fan by crossing successive outgoing edges.
     * @param v Interior vertex.
     * @return Incident faces in traversal order, or an empty ring for a broken fan.
     */
    [[nodiscard]] Ring Fan(Index v) const;

    /**
     * @brief Collects a simple patch boundary and its interior edges.
     * @param cells Indices of contiguous polygons.
     * @param start Desired first vertex or the invalid index for the smallest vertex.
     * @param hidden Output undirected interior sides.
     * @return Single directed outer loop, or empty for a branching boundary.
     */
    [[nodiscard]] Ring Boundary(const Ring& cells, Index start, Edges& hidden) const;

    /**
     * @brief Tests a simultaneous contraction without publishing partial face edits.
     * @param pairs Sorted endpoint pairs with disjoint vertices.
     * @param remove Cells to discard.
     * @param shorten Cells expected to lose a side.
     * @param seeds Accumulated smoothing centers.
     * @param fresh Create a new vertex for a collapsed diagonal.
     * @return True after accepting the entire edit.
     */
    bool Contract(
        const Edges& pairs,
        const Set&   remove,
        const Set&   shorten,
        Set&         seeds,
        bool         fresh = false);
};
}

#endif
