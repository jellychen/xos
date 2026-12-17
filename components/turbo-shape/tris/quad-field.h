/**
 * @file quad-field.h
 * @brief Stores tangent frames and lattice origins on an oriented triangle complex.
 */

#ifndef TS_TRIS_QUAD_FIELD_H
#define TS_TRIS_QUAD_FIELD_H

#include <array>
#include <cstdint>
#include <span>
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
     * @brief Builds adjacency and feature flags and estimates local sample density.
     * @param target Requested number of output quads.
     * @param sharp Whether to preserve dihedral angles above sixty degrees.
     * @param boundary Whether to constrain open contours.
     * @param adaptive Whether to vary lattice spacing with the normal field.
     * @return False for invalid topology, collapsed triangles or undefined surface area.
     */
    bool Prepare(int target, bool sharp, bool boundary, bool adaptive);

    /**
     * @brief Aligns neighboring frames up to a quarter turn, then solves their grid offsets.
     */
    void Optimize();

    /**
     * @brief Recognizes complete planar grid patches bounded by four straight sides.
     * @return Aligned rectangular patches or an empty set for a general surface.
     */
    [[nodiscard]] std::vector<Quad> Rectangles() const;

    /**
     * @brief Pairs compatible triangles and resolves singular cells with shared edge splits.
     * @param minimumCost Whether to minimize the lattice alignment cost at maximum flow.
     * @return Quad patches in input winding order, referring to the updated point array.
     */
    [[nodiscard]] std::vector<Quad> Extract(bool minimumCost);
};

}

#endif
