/**
 * @file ruled-separation.h
 * @brief Tests positive quadratic ruled walls with intersecting control hulls.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_RULED_SEPARATION_H
#define TS_SOLID_TOPO_RULED_SEPARATION_H

#include "solid/surface/surface.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Proves strict separation by refining overlapping rational hulls.
 * @param first Candidate quadratic ruled wall.
 * @param second Other wall.
 * @param margin Required gap in model units.
 * @param work Remaining projection budget.
 * @return True only if all pairs of subpatches have a separating plane.
 */
[[nodiscard]] bool
SeparateRuled(const Surface& first, const Surface& second, double margin, std::size_t& work);

}

#endif
