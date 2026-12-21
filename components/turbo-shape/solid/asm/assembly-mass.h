/**
 * @file assembly-mass.h
 * @brief Reports combined measurements of placed solids in physical units.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_ASM_ASSEMBLY_MASS_H
#define TS_SOLID_ASM_ASSEMBLY_MASS_H

#include <glm/mat3x3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Complete mass properties of the placed solids. Overlapping instances add independently.
 */
struct AssemblyMass {
    /**
     * @brief Total material volume in cubic millimeters and total mass in kilograms.
     */
    double volume_mm3_ = 0., mass_kg_ = 0.;

    /**
     * @brief World center in millimeters and inertia about that center in world axes.
     */
    glm::dvec3 center_mm_{};
    glm::dmat3 inertia_kg_mm2_{0.};
};

}

#endif
