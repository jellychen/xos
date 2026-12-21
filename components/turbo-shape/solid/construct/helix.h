/**
 * @file helix.h
 * @brief Describes constant pitch screw sweeps with optional radial displacement.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CONSTRUCT_HELIX_H
#define TS_SOLID_CONSTRUCT_HELIX_H

#include "solid/topo/rotation-axis.h"

namespace XOS::TS::Solid {

/**
 * @brief A right-handed rotation with signed axial travel and optional radial offsets.
 */
struct Helix {
    /**
     * @brief World axis with a nonzero direction, normalized on entry.
     */
    RotationAxis axis_{};

    /**
     * @brief Signed rise per revolution and positive number of turns.
     */
    double pitch_ = 1., turns_ = 1.;

    /**
     * @brief Borrowed (turn, offset) knots in ascending order, constant outside the knot range.
     */
    std::span<const glm::dvec2> law_{};

    /**
     * @brief Requested maximum wall displacement in model units, from 1e-6 up to but excluding 1e3.
     */
    double tolerance_ = 1.e-4;

    /**
     * @brief Keep consecutive tensor spans together across half turns, splitting at law knots.
     */
    bool continuous_flanks_ = false;
};

/**
 * @brief Builds a capped screw sweep about a world axis.
 * @param profile Placed sketch with optional holes.
 * @param helix Motion and accuracy. The section must lie in one meridian half-plane.
 * @return Validated body or failure on unsafe geometry or excessive refinement.
 */
[[nodiscard]] Body SweepHelix(const Region& profile, const Helix& helix);

/**
 * @brief Builds a capped screw sweep about a world axis.
 * @param profile Closed planar curves in world coordinates, exterior loop first.
 * @param helix Motion and accuracy. The section must lie in one meridian half-plane.
 * @return Validated body or failure on unsafe geometry or excessive refinement.
 */
[[nodiscard]] Body SweepHelix(std::span<const Curve> profile, const Helix& helix);

}

#endif
