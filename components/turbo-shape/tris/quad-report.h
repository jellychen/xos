/**
 * @file quad-report.h
 * @brief Describes the most recent quadrangulation and its acceptance tests.
 */

#ifndef TS_TRIS_QUAD_REPORT_H
#define TS_TRIS_QUAD_REPORT_H

#include <cstddef>
#include <optional>

namespace XOS::TS {

/**
 * @brief Identifies the last failed acceptance test without returning a partial mesh.
 */
enum class QuadStatus {
    /**
     * @brief No conversion has run.
     */
    EMPTY,

    /**
     * @brief All checks passed.
     */
    SUCCESS,

    /**
     * @brief Invalid arguments, incident topology, intersections or coordinates.
     */
    INVALID_INPUT,

    /**
     * @brief The constructed patches do not fit in the supplied face budget.
     */
    BUDGET,

    /**
     * @brief Invalid output connectivity, surface contact or a changed component.
     */
    TOPOLOGY,

    /**
     * @brief A protected feature chain or corner was lost.
     */
    FEATURE,

    /**
     * @brief A sample exceeded the surface error limit.
     */
    DEVIATION,

    /**
     * @brief A cell is degenerate, inverted or too distorted.
     */
    DISTORTION
};

/**
 * @brief Quality measurements on the actual floating-point output, before publication.
 */
struct QuadReport {
    /**
     * @brief Result of the most recent conversion.
     */
    QuadStatus status_ = QuadStatus::EMPTY;

    /**
     * @brief Whether geometry determined the budget.
     */
    bool automatic_ = false;

    /**
     * @brief Initial geometric estimate, or the user limit for manual mode.
     */
    size_t estimated_faces_ = 0;

    /**
     * @brief Effective budget after fitting the minimum conforming patch layout.
     */
    size_t face_limit_ = 0;

    /**
     * @brief Number of candidate quadrilaterals.
     */
    size_t faces_ = 0;

    /**
     * @brief Whether the verified result has no boundary.
     */
    bool watertight_ = false;

    /**
     * @brief Number of constrained straight runs between corners or junctions.
     */
    size_t feature_chains_ = 0;

    /**
     * @brief Interior vertices whose valence differs from four.
     */
    size_t irregular_vertices_ = 0;

    /**
     * @brief Length of the source bounding box diagonal in model units.
     */
    double scale_ = 0;

    /**
     * @brief Largest sampled distance from the input to the result in model units.
     */
    double source_error_ = 0;

    /**
     * @brief Largest sampled distance from the result to the input in model units.
     */
    double result_error_ = 0;

    /**
     * @brief Acceptance limit applied in both directions.
     */
    double max_error_ = 0;

    /**
     * @brief Bidirectional distance bound in model units for a source-triangle subdivision.
     * @details Absent when the output has only been checked by distance sampling.
     */
    std::optional<double> surface_bound_;

    /**
     * @brief Largest relative volume change among matched closed components.
     */
    double volume_error_ = 0;

    /**
     * @brief Coefficient of variation of the four edge lengths over all cells.
     */
    double edge_cv_ = 0;

    /**
     * @brief Coefficient of variation of triangulated cell areas.
     */
    double area_cv_ = 0;

    /**
     * @brief Smallest signed corner sine relative to the cell normal. One is rectangular.
     */
    double min_jacobian_ = 1;

    /**
     * @brief Largest ratio of longest to shortest side within a single quad.
     */
    double max_aspect_ = 1;
};

}

#endif
