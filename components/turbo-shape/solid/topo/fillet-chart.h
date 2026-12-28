/**
 * @file fillet-chart.h
 * @brief Reconstructs the rational trims of two intersecting fillets for measurement.
 * @details Adapted from NVIDIA USD BRep SmSurfaceDropLib and SmCone. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_FILLET_CHART_H
#define TS_SOLID_TOPO_FILLET_CHART_H

#include "boundary.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Temporary quarter-cylinder chart with counterclockwise UV trims.
 */
struct FilletChart {
    /**
     * @brief Rational support and closed loop including the shared cubic in parameter space.
     */
    Surface            support_;
    std::vector<Curve> boundary_;

    /**
     * @brief Lower V bound for the nested face integrals.
     */
    double minimum_v_;

    /**
     * @brief Locates a common cubic on a verified unequal-radius corner.
     * @param shell Bound shell after validation, borrowed for this call only.
     * @param face Candidate cylindrical profile index.
     * @param epsilon Shell resolution for the two-cylinder separation test.
     * @return Directed common use on this face, absent for other profiles.
     */
    [[nodiscard]] static std::optional<unsigned>
    SharedUse(const Boundary& shell, unsigned face, double epsilon);

    /**
     * @brief Reconstructs the chart after the two-cylinder separation check.
     * @param shell Unchanged boundary used to locate the common edge.
     * @param shared Directed use returned by SharedUse for this boundary.
     * @return Owned support and trims, absent on a failed or cancelled projection.
     */
    [[nodiscard]] static std::optional<FilletChart> Create(const Boundary& shell, unsigned shared);
};

}

#endif
