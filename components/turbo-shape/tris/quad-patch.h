/**
 * @file quad-patch.h
 * @brief Stores provisional chart polygons during contour repair and valence reduction.
 */

#ifndef TS_TRIS_QUAD_PATCH_H
#define TS_TRIS_QUAD_PATCH_H

#include "quad-field.h"

#include "base/math/spatial/aabb/box-tree.h"

#include <unordered_map>

namespace XOS::TS::Detail::Grid {

/**
 * @brief Keeps editable rings separate from the certified solid and reuses the projection tree.
 */
struct GridPatch {
    using Ring    = std::vector<Index>;
    using Faces   = std::vector<Ring>;
    using Set     = std::unordered_set<Index>;
    using EdgeMap = std::unordered_map<uint64_t, Index>;

    /**
     * @brief The immutable triangle target and its spatial acceleration data.
     */
    const Field&        target_;
    std::vector<Bounds> boxes_;
    BoxTree             tree_;

    /**
     * @brief Dense vertex positions and cyclic, consistently directed polygon corners.
     */
    std::vector<Vec> points_;
    Faces            faces_;

    /**
     * @brief Builds a projection index for the resampled triangles.
     * @param target Borrowed triangle field for this island.
     */
    explicit GridPatch(const Field& target);

    /**
     * @brief Fills short boundary loops with consecutive quadrilateral ears.
     */
    void Fill();

    /**
     * @brief Filters disconnected and branching patches before refilling exposed loops.
     */
    void Clean();

    /**
     * @brief Removes unused points without reordering retained ones.
     */
    void Compact();

    /**
     * @brief Compacts a local edit in first-use order and relaxes its surrounding cells.
     * @param seeds Original indices at the center of the changes.
     */
    void Finish(const Set& seeds);

    /**
     * @brief Projects five Jacobi iterations onto the triangle target with a fixed rim.
     * @param seeds Null for a global pass or the centers of a three-ring patch.
     */
    void Smooth(const Set* seeds = nullptr);

    /**
     * @brief Splits a large cell along a direction which continues existing edge flow.
     * @param degree Number of sides to split, either six or seven.
     */
    void Split(size_t degree);

    /**
     * @brief Collapses the shortest quad strips between triangles and sinks.
     */
    void Strips();

    /**
     * @brief Joins adjacent pentagons along their common edge.
     */
    void Pentagons();

    /**
     * @brief Rotates paired quads to lower excess valence.
     */
    void Rotate();

    /**
     * @brief Repartitions a closed triangle and pentagon fan into quads.
     */
    void ConvertFans();

    /**
     * @brief Merges valence-three vertices across a single quad.
     */
    void Diagonals();

    /**
     * @brief Removes doublets where two quads share two consecutive sides.
     */
    void Doublets();

    /**
     * @brief Removes a triangular patch bounded by three- and five-valent vertices.
     */
    void MergeFans();

    /**
     * @brief Closes a valence-three corner with high-valence sides.
     */
    void Corners();

    /**
     * @brief Redistributes a triangle around an overloaded fan center.
     */
    void SplitFans();

    /**
     * @brief Reconnects a six-sided patch enclosing adjacent three-valent vertices.
     */
    void EdgePairs();

    /**
     * @brief Packs a directed side for an adjacency lookup.
     * @param a Tail index.
     * @param b Head index.
     * @return Directed key.
     */
    static uint64_t Side(Index a, Index b) {
        return (uint64_t(a) << 32) | b;
    }
};
}

#endif
