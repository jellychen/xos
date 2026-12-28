/**
 * @file intersection-trace.h
 * @brief Builds synchronized splines for a non-isolated surface intersection.
 */

#ifndef TS_SOLID_QUERY_INTERSECTION_TRACE_H
#define TS_SOLID_QUERY_INTERSECTION_TRACE_H

#include "intersection-station.h"
#include "solid/curve/curve.h"

#include <optional>
#include <span>

namespace XOS::TS::Solid {

/**
 * @brief A spatial edge and two trims in the same increasing parameter direction.
 */
struct IntersectionTrace {
    /**
     * @brief Contact type of the accepted spans.
     */
    enum class Kind {
        /**
         * @brief Transversal intersection.
         */
        CROSSING,
        /**
         * @brief March seeded on a tangential intersection.
         */
        TANGENT,
        /**
         * @brief Multi-span crossing with all retained angles below five degrees.
         */
        NEAR_TANGENT
    };

    /**
     * @brief Spatial spline and UV splines in support order.
     */
    Curve                edge_;
    std::array<Curve, 2> trims_;

    /**
     * @brief Contact type and maximum retained station deviation, not a bound between samples.
     */
    Kind   kind_;
    double deviation_;

    /**
     * @brief Converts a corrected march to three piecewise cubic curves.
     * @param samples Stations with strictly increasing parameters.
     * @param tolerance Spatial separation threshold for discarding a short trace.
     * @param tangent Whether the initial point belongs to a tangent curve.
     * @return Synchronized curves, absent for isolated, short or invalid input.
     */
    [[nodiscard]] static std::optional<IntersectionTrace>
    Build(std::span<const IntersectionStation> samples, double tolerance, bool tangent = false);
};

}

#endif
