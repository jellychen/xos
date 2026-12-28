/**
 * @file drop-origin.h
 * @brief Finds the first regular projection on an open spline support.
 */

#ifndef TS_SOLID_QUERY_DROP_ORIGIN_H
#define TS_SOLID_QUERY_DROP_ORIGIN_H

#include "point-solve.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Initial minimization stages for a single open chart.
 */
struct DropOrigin {
    /**
     * @brief Control net guess, grid selection and local solver seed.
     */
    glm::dvec2 polygon_, rough_, refined_;

    /**
     * @brief First local minimum before seam processing.
     */
    PointMinimum minimum_;

    /**
     * @brief Whether the control net required a grid search.
     */
    bool suspicious_;

    /**
     * @brief Searches one nonperiodic polynomial chart for the initial drop.
     * @param patch Validated polynomial support.
     * @param target Cartesian start of the spatial curve.
     * @param low Minimum parameters of the search rectangle.
     * @param high Maximum parameters of the search rectangle.
     * @param tolerance Spatial approximation tolerance of the drop.
     * @return Candidate or no value for invalid inputs or unsupported recovery.
     */
    [[nodiscard]] static std::optional<DropOrigin> Find(
        TensorEvaluator& patch,
        glm::dvec3       target,
        glm::dvec2       low,
        glm::dvec2       high,
        double           tolerance) noexcept;

    /**
     * @brief Applies seam-side checks before tangent refinement and local minimization.
     * @param patch Polynomial support.
     * @param target Point on a spatial edge.
     * @param low Lower natural limits.
     * @param high Upper natural limits.
     * @param tolerance Solver tolerance.
     * @param seam Confirmed closed coordinate, absent for an open chart.
     * @return Minimum before the opposite boundary is enumerated.
     */
    [[nodiscard]] static std::optional<DropOrigin> Find(
        TensorEvaluator&   patch,
        glm::dvec3         target,
        glm::dvec2         low,
        glm::dvec2         high,
        double             tolerance,
        std::optional<int> seam) noexcept;
};

}

#endif
