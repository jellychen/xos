/**
 * @file drop-accuracy.h
 * @brief Tests a proposed UV projection against its spatial curve.
 */

#ifndef TS_SOLID_QUERY_DROP_ACCURACY_H
#define TS_SOLID_QUERY_DROP_ACCURACY_H

#include "drop-span.h"
#include "solid/surface/surface.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Normal projection statistics for one cubic Hermite interval.
 */
struct DropAccuracy {
    /**
     * @brief Whether every interior probe satisfied the projection tolerance.
     */
    bool accepted_ = true;

    /**
     * @brief Largest normal offset, its curve parameter and maximum lateral error.
     */
    double distance_{}, parameter_{}, deviation_{};

    /**
     * @brief Checks the three interior samples in increasing parameter order.
     * @param support Regular tensor support of the projected interval.
     * @param edge Original spatial spline in its native parameterization.
     * @param span Candidate UV endpoint positions and derivatives.
     * @param low Lower bounds of the UV region.
     * @param high Upper bounds of the UV region.
     * @param tolerance Maximum lateral error at unit offset.
     * @return Statistics up to the first failed probe, absent for invalid or singular data.
     */
    [[nodiscard]] static std::optional<DropAccuracy> Test(
        const Surface&  support,
        const Curve&    edge,
        const DropSpan& span,
        glm::dvec2      low,
        glm::dvec2      high,
        double          tolerance) noexcept;
};

}

#endif
