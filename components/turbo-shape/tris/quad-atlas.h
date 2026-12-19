/**
 * @file quad-atlas.h
 * @brief Constructs a seamless integer grid on a triangular surface with rotational singularities.
 */

#ifndef TS_TRIS_QUAD_ATLAS_H
#define TS_TRIS_QUAD_ATLAS_H

#include "quad-field.h"

#include <functional>

#include <glm/vec2.hpp>

namespace XOS::TS::Detail::Grid {

/**
 * @brief Stores one island throughout resampling, frame transport and lattice extraction.
 * @details The input must have oriented closed fans. A chart is local to one triangle.
 *          A directed seam maps the opposite chart back by a clockwise quarter turn count.
 */
struct Atlas {
    using Receiver = std::function<bool(const Atlas&)>;

    /**
     * @brief Solves closed islands with the organic field settings, without certifying a solid.
     * @param source Prepared triangle adjacency.
     * @param targetTriangles Desired resampled triangle count across all components.
     * @param receive Borrows each solved island during the call.
     * @return True if all islands are parameterized and accepted.
     */
    [[nodiscard]] static bool
    Solve(const Field& source, size_t targetTriangles, const Receiver& receive);

    /**
     * @brief Resampled triangles and their two orthogonal tangent axes, the second implicit.
     */
    Field mesh_;

    /**
     * @brief Outgoing corners per vertex and signed normal angles per halfedge in radians.
     */
    std::vector<std::vector<Index>> fans_;
    std::vector<double>             angles_;

    /**
     * @brief Desired intervals in model units, edge transitions and constant coordinate locks.
     */
    std::vector<glm::dvec2> pitch_;
    std::vector<int>        rotation_, lock_;

    /**
     * @brief Solved corner coordinates and vertices with nontrivial rotational holonomy.
     */
    std::vector<glm::dvec2> uv_;
    std::vector<Index>      cones_;

    /**
     * @brief Field defects before simplification and sharp angle threshold in radians.
     */
    size_t defects_ = 0;
    double sharp_   = 0;

    /**
     * @brief Retrieves the directed edge vector in model space.
     * @param e Triangle corner offset.
     * @return Vector from the current to the following vertex.
     */
    [[nodiscard]] Vec Edge(Index e) const {
        return mesh_.points_[mesh_.corners_[Next(e)]] - mesh_.points_[mesh_.corners_[e]];
    }

    /**
     * @brief Reduces high-density inputs before the isotropic pass.
     * @param source Full triangle field.
     * @param faces Triangle IDs of the connected island.
     * @param goal Target triangle count.
     * @param reduced Output requiring an independent connectivity check.
     * @return True when a smaller nonempty candidate was obtained.
     */
    [[nodiscard]] static bool
    Thin(const Field& source, std::span<const Index> faces, size_t goal, Field& reduced);

    /**
     * @brief Builds a curvature-adaptive sampling from an oriented triangle island.
     * @param input Source mesh with face adjacency.
     * @param faces Breadth-first list of source triangle numbers for this island.
     * @param length Equilateral reference edge length in model units.
     * @return Whether a nonempty resampled island was obtained.
     */
    [[nodiscard]] bool Resample(const Field& input, std::span<const Index> faces, double length);

    /**
     * @brief Solves the curvature-guided four-way direction and scale fields.
     * @return Whether all faces have finite tangent frames.
     */
    [[nodiscard]] bool Orient();

    /**
     * @brief Removes opposite singularities using constrained local angle relaxation.
     */
    void CancelPairs();

    /**
     * @brief Reconciles directional derivatives on adjacent charts before integration.
     * @return True when the correction is finite.
     */
    [[nodiscard]] bool CorrectCurl();

    /**
     * @brief Integrates the prescribed field with signed permutation and integer seam constraints.
     * @return Whether every chart has consistent finite coordinates.
     */
    [[nodiscard]] bool Integrate();

    /**
     * @brief Intersects integer isolines, traces cycles and smooths the resulting polygons.
     * @param vertices Destination for projected positions.
     * @param polygons Destination for oriented raw cell rings, before solid certification.
     * @return True when cells could be extracted from the cover.
     */
    [[nodiscard]] bool Extract(
        std::vector<Vec>&                vertices,
        std::vector<std::vector<Index>>& polygons) const;
};
}

#endif
