/**
 * @file exterior.h
 * @brief Planar cells and retained source polygons of a reconstructed solid boundary.
 */

#ifndef TS_SURFACE_DOCTOR_EXTERIOR_H
#define TS_SURFACE_DOCTOR_EXTERIOR_H

#include "shells.h"

namespace XOS::TS::Surface::Doctor::Detail {

using Loop = std::vector<glm::dvec3>;

/**
 * @brief Keeps coordinates in double precision until neighboring cells share the same seam.
 */
struct Exterior {
    /**
     * @brief All faces of affected components, and the uncut ones that remain outside.
     */
    std::vector<Face> affected_, kept_;

    /**
     * @brief Convex fragments paired with the original owner for property transfer.
     */
    std::vector<std::pair<Face, Loop>> pieces_;

    /**
     * @brief Roundoff tolerance independent of the user-selected physical seam threshold.
     */
    double epsilon_ = 0;

    /**
     * @brief Replaces only the affected components and reconciles shared side subdivisions.
     * @param mesh Private closed surface.
     * @param shells Source shell labels and orientations.
     * @return True after all paired edges and vertex fans pass topology validation.
     */
    [[nodiscard]] bool Assemble(Mesh& mesh, const Shells& shells) const;
};

}

#endif
