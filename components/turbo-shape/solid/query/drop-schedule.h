/**
 * @file drop-schedule.h
 * @brief Projects one polynomial chart along a spatial spline.
 */

#ifndef TS_SOLID_QUERY_DROP_SCHEDULE_H
#define TS_SOLID_QUERY_DROP_SCHEDULE_H

#include "drop-accuracy.h"
#include "drop-step.h"

#include <utility>
#include <vector>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Optional observations of a regular drop, including unfinished traces.
 */
struct DropSchedule {
    /**
     * @brief Maximum normal distance and lateral deviation when a linear trim is sufficient.
     */
    std::optional<glm::dvec2> iso_;

    /**
     * @brief True when SMLib would force an inaccurate short span into the trim.
     */
    bool shortfall_ = false;

    /**
     * @brief Trial intervals with their predictions and local solutions.
     */
    std::vector<std::pair<glm::dvec2, DropStep>> trials_;

    /**
     * @brief Hermite intervals and normal-line tests, including rejected intervals.
     */
    std::vector<std::pair<DropSpan, DropAccuracy>> tests_;

    /**
     * @brief Scales a spatial tolerance by the mean tangent lengths of the natural chart.
     * @param support Polynomial spline surface before restriction to the face domain.
     * @param approximation Positive spatial projection tolerance.
     * @return U and V tolerances, or no value for a failed derivative sample.
     */
    [[nodiscard]] static std::optional<glm::dvec2> Tolerance(
        const Surface& support,
        double         approximation);

    /**
     * @brief Builds one continuous UV trim without a caller-provided sequence of trial parameters.
     * @param support Polynomial tensor patch with optional collapsed starting side.
     * @param edge Spatial spline on its natural interval.
     * @param interval Requested subinterval of the edge.
     * @param low Minimum surface parameters.
     * @param high Maximum surface parameters.
     * @param tolerance Boundary tangent tolerances.
     * @param approximation Spatial tolerance for the normal-line checks.
     * @param observations Optional reusable diagnostics, cleared before the search.
     * @param peak Optional normal and lateral maxima on complete regular trims.
     * @return A complete linear or cubic trim or no curve for unsupported, partial or failed
     * projections.
     */
    [[nodiscard]] static std::optional<Curve> Project(
        const Surface& support,
        const Curve&   edge,
        glm::dvec2     interval,
        glm::dvec2     low,
        glm::dvec2     high,
        glm::dvec2     tolerance,
        double         approximation,
        DropSchedule*  observations = nullptr,
        glm::dvec2*    peak         = nullptr);
};

}

#endif
