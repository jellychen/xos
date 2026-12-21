/**
 * @file axial-separation.h
 * @brief Resolves overlapping hulls of coaxial walls and annular shoulders.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_AXIAL_SEPARATION_H
#define TS_SOLID_TOPO_AXIAL_SEPARATION_H

#include "boundary.h"

namespace XOS::TS::Solid::Detail {
/**
 * @brief Proves disjoint interiors by comparing radial sections rather than their boxes.
 * @param shell Bound and oriented shell.
 * @param a First face.
 * @param b Second face.
 * @param epsilon Numerical distance threshold.
 * @param work Remaining geometric checks.
 * @return True only when radial separation is established.
 */
[[nodiscard]] bool
AxialSeparation(const Boundary& shell, unsigned a, unsigned b, double epsilon, std::size_t& work);
}
#endif
