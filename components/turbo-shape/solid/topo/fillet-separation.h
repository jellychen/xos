/**
 * @file fillet-separation.h
 * @brief Certifies the common trim of two unequal quarter cylinders.
 */

#ifndef TS_SOLID_TOPO_FILLET_SEPARATION_H
#define TS_SOLID_TOPO_FILLET_SEPARATION_H

#include "boundary.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Checks the unique intersection branch of a right-angle pair of fillets.
 * @param shell Connected boundary with certified directed cylindrical profiles.
 * @param first Candidate face.
 * @param second Other candidate face.
 * @param epsilon Spatial roundoff allowance.
 * @return True if the only possible contact is the shared trim.
 */
[[nodiscard]] bool
IsFilletMitre(const Boundary& shell, unsigned first, unsigned second, double epsilon);

}

#endif
