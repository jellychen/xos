/**
 * @file variable-net.h
 * @brief Builds rail-constrained circular fillet surfaces in the original travel domain.
 * @details Adapted from N_CreateSkinSrfBoundaryContinuity. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_NET_H
#define TS_SOLID_BLEND_VARIABLE_NET_H

#include "variable-circular.h"
#include "variable-chart.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Interpolates the interior of polynomial cross sections and preserves both rails.
 * @param sections Synchronized sections produced by MakeCircularSections.
 * @param tolerance Approximation tolerance for the constrained removal pass.
 * @return Intermediate tensor before native knot spacing or an empty handle on failure.
 */
[[nodiscard]] Surface FitVariableNet(const CircularSections& sections, double tolerance);

/**
 * @brief Builds the physical support before intersection and trimming.
 * @param center Rolling centerline.
 * @param rails Lifted profiles in cross-section order.
 * @param tolerance Active approximation tolerance.
 * @return Untrimmed support or an empty handle for a failed fit or unsafe knot spacing.
 */
[[nodiscard]] inline Surface
VariableSupport(const Curve& center, std::array<Curve, 2> rails, double tolerance) {
    const auto sections = MakeCircularSections(center, std::move(rails), tolerance);
    if (!sections) {
        return {};
    }
    return VariableChart::Conditioned(FitVariableNet(*sections, tolerance));
}

}

#endif
