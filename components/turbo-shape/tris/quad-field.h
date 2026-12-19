/**
 * @file quad-field.h
 * @brief Stores tangent frames and lattice origins on an oriented triangle complex.
 */

#ifndef TS_TRIS_QUAD_FIELD_H
#define TS_TRIS_QUAD_FIELD_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <unordered_set>
#include <vector>

#include <glm/vec3.hpp>

namespace XOS::TS::Detail::Grid {
using Vec   = glm::dvec3;
using Index = uint32_t;
using Quad  = std::array<Index, 4>;

/**
 * @brief Keeps the two directions of an edge under one integer key.
 * @param a First endpoint.
 * @param b Second endpoint.
 * @return Packed pair with the smaller endpoint first.
 */
inline uint64_t Key(Index a, Index b) noexcept {
    return a < b ? (uint64_t(a) << 32) | b : (uint64_t(b) << 32) | a;
}

/**
 * @brief Advances to the next side of a triangle without crossing into the next triangle.
 * @param edge Directed edge offset in the triangle index array.
 * @return Directed edge starting at the previous tip.
 */
inline Index Next(Index edge) noexcept {
    return edge % 3 == 2 ? edge - 2 : edge + 1;
}

/**
 * @brief Holds one frame per triangle. Edges are indexed by the offset of their tail.
 */
struct Field {
    /**
     * @brief Input coordinates and three consecutive vertex indices per oriented triangle.
     */
    std::vector<Vec>   points_;
    std::vector<Index> corners_;

    /**
     * @brief Twin halfedge, or the edge itself at a boundary, and feature constraints.
     */
    std::vector<Index>         twin_;
    std::vector<unsigned char> fixed_;

    /**
     * @brief Unit normal, tangent direction, and a representative of the periodic position field.
     */
    std::vector<Vec> normals_;
    std::vector<Vec> directions_;
    std::vector<Vec> origins_;

    /**
     * @brief Local length in model units of one grid interval on each face.
     */
    std::vector<double> spacing_;

    /**
     * @brief Original locked sides and their child segments after conforming splits.
     */
    std::unordered_set<uint64_t> constraints_;

    /**
     * @brief Explicit source edge chains, remapped when interior stars are removed.
     */
    std::vector<std::array<Index, 2>> guides_;

    /**
     * @brief Cosine of the protected dihedral angle.
     */
    double sharp_cosine_ = .5;

    /**
     * @brief Builds adjacency and feature flags and estimates local sample density.
     * @param target Requested number of output quads.
     * @param sharp Whether to preserve dihedral angles above the configured threshold.
     * @param boundary Whether to constrain open contours.
     * @param adaptive Whether to vary lattice spacing with the normal field.
     * @return False for invalid topology, collapsed triangles or undefined surface area.
     */
    bool Prepare(int target, bool sharp, bool boundary, bool adaptive);

    /**
     * @brief Estimates a baseline grid size from integrated bending and feature length.
     * @param tolerance Optional distance limit in model units, zero for automatic accuracy.
     * @return Desired number of cells before accounting for indivisible patches.
     */
    [[nodiscard]] size_t Estimate(double tolerance) const;

    /**
     * @brief Removes flat three-triangle stars without moving any retained vertex.
     * @return True if the adjacency must be rebuilt.
     */
    bool RemoveStars();

    /**
     * @brief Reconstructs a regular lattice from alternate input diagonals and cap fans.
     * @return A complete tiling, or an empty vector when general matching is needed.
     */
    [[nodiscard]] std::vector<Quad> Recover();

    /**
     * @brief Aligns neighboring frames up to a quarter turn, then solves their grid offsets.
     * @param simplify Cancel short opposite defects on unprotected closed meshes.
     * @return Number of angular defects removed before the origin solve.
     */
    size_t Optimize(bool simplify = false);

    /**
     * @brief Rotates tangent axes while keeping all mesh positions and indices.
     * @return Net decrease in nonzero quarter-turn defects.
     */
    size_t SimplifyDirections();

    /**
     * @brief Recognizes complete planar grid patches bounded by four straight sides.
     * @return Aligned rectangular patches or an empty set for a general surface.
     */
    [[nodiscard]] std::vector<Quad> Rectangles() const;

    /**
     * @brief Pairs compatible triangles and resolves singular cells with shared edge splits.
     * @param minimumCost Whether to minimize the lattice alignment cost at maximum flow.
     * @param budget Optional face budget for fully split, reduced triangle layouts.
     * @return Quad patches in input winding order, referring to the updated point array.
     */
    [[nodiscard]] std::vector<Quad> Extract(bool minimumCost, size_t budget = 0);
};

}

#endif
