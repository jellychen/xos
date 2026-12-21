/**
 * @file sweep-profile.h
 * @brief Describes a section reconstructed from natural wall boundaries.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_SWEEP_PROFILE_H
#define TS_SOLID_TOPO_SWEEP_PROFILE_H

#include "boundary.h"

#include "solid/curve/curve.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief One generator followed from the start cap to the end cap.
 */
struct SweepRail {
    /**
     * @brief Directed lower edge of the next wall and the expected next profile rail.
     */
    unsigned edge_, next_;

    /**
     * @brief Unmoved generator, expressed in the initial section.
     */
    Curve curve_;
};

/**
 * @brief Read each cap loop backwards to recover the oriented profile of the wall strip.
 * @param shell Sewn candidate.
 * @param inlet Initial planar face.
 * @param plane Oriented frame for the section at the inlet.
 * @param degree Expected longitudinal degree.
 * @param rails Receives the starting edge and profile curve of every strip.
 * @param epsilon Minimum resolvable length.
 * @return True for a simple planar section with consistent inner rings.
 */
[[nodiscard]] bool ReadSweepProfile(
    const Boundary&         shell,
    unsigned                inlet,
    const PlaneForm&        plane,
    unsigned                degree,
    std::vector<SweepRail>& rails,
    double                  epsilon);
}

#endif
