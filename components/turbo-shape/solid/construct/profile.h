/**
 * @file profile.h
 * @brief Validates planar curve chains shared by capped sweeps.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CONSTRUCT_PROFILE_H
#define TS_SOLID_CONSTRUCT_PROFILE_H

#include "solid/curve/curve.h"
#include "solid/surface/plane.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Chooses a well-conditioned plane from the longest baseline and greatest altitude.
 * @param profile Clamped spatial curves.
 * @param direction Unit travel direction.
 * @param frame Receives an orthonormal plane facing along the sweep.
 * @param epsilon Receives the coordinate roundoff allowance.
 * @return True only if every control lies in the common plane.
 */
[[nodiscard]] bool
Placement(std::span<const Curve> profile, glm::dvec3 direction, PlaneForm& frame, double& epsilon);

/**
 * @brief Separates complete loops without inserting implicit gap-closing edges.
 * @param profile Spatial input in chain order.
 * @param epsilon Endpoint tolerance from the common plane.
 * @param pieces Receives normalized spans.
 * @param offsets Receives loop starts and one final sentinel.
 * @return True for one exterior and up to 64 subsequent loops.
 */
[[nodiscard]] bool Chains(
    std::span<const Curve> profile,
    double                 epsilon,
    std::vector<Curve>&    pieces,
    std::vector<unsigned>& offsets);

}

#endif
