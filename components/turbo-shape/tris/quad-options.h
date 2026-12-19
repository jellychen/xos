/**
 * @file quad-options.h
 * @brief Defines geometric constraints and a hard output budget for quad rebuilding.
 */

#ifndef TS_TRIS_QUAD_OPTIONS_H
#define TS_TRIS_QUAD_OPTIONS_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace XOS::TS {

/**
 * @brief Controls the resolution, feature constraints and surface approximation.
 */
struct QuadOptions {
    /**
     * @brief Maximum total number of quadrilaterals, or no value for automatic sizing.
     * @details An explicit zero is invalid. An automatic job may add cells for feature chains.
     */
    std::optional<size_t> max_faces_;

    /**
     * @brief Dihedral threshold in degrees, strictly between zero and 180.
     */
    double sharp_angle_ = 60;

    /**
     * @brief Bidirectional sample tolerance in model units. Zero selects a scale-aware limit.
     */
    double max_deviation_ = 0;

    /**
     * @brief Maximum fractional volume change for each closed shell.
     */
    double max_volume_error_ = .1;

    /**
     * @brief Lock feature chains and their junctions.
     */
    bool preserve_sharp_ = true;

    /**
     * @brief Require the original open contours, allowing straight edges to be resampled.
     */
    bool preserve_boundary_ = true;

    /**
     * @brief Request shorter intervals in high-curvature regions.
     */
    bool adaptive_scale_ = false;

    /**
     * @brief Minimize the cost of pairing triangles on the general graph.
     */
    bool minimum_cost_flow_ = false;

    /**
     * @brief Require a source-triangle subdivision with a continuous distance bound.
     * @details Keeps the original vertices and creates exactly three quads per input triangle.
     */
    bool preserve_triangles_ = false;

    /**
     * @brief Additional edges to preserve, as pairs of original vertex indices.
     * @details Each pair must be an actual input edge. Winding and duplicates are ignored.
     */
    std::vector<std::array<uint32_t, 2>> guides_{};

    /**
     * @brief Compare a second layout with fewer direction defects during scan reduction.
     * @details Requires a closed unconstrained scan, manual budget and disabled crease locks.
     *          Keeps the initial layout if bending or bidirectional distances regress.
     */
    bool simplify_singularities_ = false;

    /**
     * @brief Fit an unconstrained reduced scan once more after choosing its connectivity.
     * @details Disable for faster previews. Preserved features and exact layouts bypass this pass.
     */
    bool refine_shape_ = true;

    /**
     * @brief Select the organic integer grid by specifying its resampling triangle count.
     * @details The extraction uses a ninety-degree field threshold, adaptive spacing and
     *          a fixed cleanup sequence. The separate face budget and geometry checks still
     *          apply. Mixed or incomplete grids fail without switching to a different layout.
     */
    std::optional<size_t> atlas_triangles_{};
};

}

#endif
