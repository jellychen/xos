/**
 * @file linear-sweep.h
 * @brief Sweeps oriented loops with optional rational boundary segments.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CONSTRUCT_LINEAR_SWEEP_H
#define TS_SOLID_CONSTRUCT_LINEAR_SWEEP_H

#include "section.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Joins section stations with exact ruled walls and a pair of planar caps.
 * @param section Normalized loops in an orthonormal frame.
 * @param translation Travel with positive normal component.
 * @param offset Signed inward displacement of the terminal wall in the sketch plane.
 * @param foot Straight part of a drafted polygon in model units.
 * @param curves Optional oriented spatial curves indexed by the outgoing section edge.
 * @return Validated single solid or a failure handle.
 */
[[nodiscard]] Body LinearSweep(
    const Section&                        section,
    const glm::dvec3&                     translation,
    double                                offset,
    double                                foot,
    std::span<const std::optional<Curve>> curves = {});

}

#endif
