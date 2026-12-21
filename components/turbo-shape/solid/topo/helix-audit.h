/**
 * @file helix-audit.h
 * @brief Checks synchronized tensor sections around a common axis.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_HELIX_AUDIT_H
#define TS_SOLID_TOPO_HELIX_AUDIT_H

#include "boundary.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Parameters inferred from the two end planes and synchronized wall charts.
 */
struct ScrewMotion {
    /**
     * @brief Initial meridian with axial and radial unit directions.
     */
    PlaneForm frame_;

    /**
     * @brief Indices of the oriented inlet and outlet planes.
     */
    unsigned inlet_ = 0, outlet_ = 0;

    /**
     * @brief Total angle and signed travel per radian.
     */
    double angle_ = 0., rise_ = 0.;

    /**
     * @brief Least initial radius and both axial limits of all control hulls.
     */
    double radius_ = 1.e100, low_ = 1.e100, high_ = -1.e100;

    /**
     * @brief Worst angular deviation between the lift parameter and the actual polar angle.
     */
    double error_ = 0.;
};

/**
 * @brief Proves separation of synchronized meridian sections from their bound tensor walls.
 * @param shell Closed shell with completed edge maps.
 * @param epsilon Spatial uncertainty of the candidate.
 * @return True only if the entire screw parameterization is injective within resolution.
 */
[[nodiscard]] bool IsSeparatedHelix(const Boundary& shell, double epsilon);

}

#endif
