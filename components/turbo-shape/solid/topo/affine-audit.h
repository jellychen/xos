/**
 * @file affine-audit.h
 * @brief Checks synchronized skins for regular section transport.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_AFFINE_AUDIT_H
#define TS_SOLID_TOPO_AFFINE_AUDIT_H

#include "boundary.h"

namespace XOS::TS::Solid::Detail {
/**
 * @brief Proves that parallel or turning affine sections of a skin cannot overlap.
 * @param shell Bounded shell with paired edge maps.
 * @param epsilon Spatial resolution.
 * @return True if all cross sections are regular and strictly ordered.
 */
[[nodiscard]] bool IsSeparatedSkin(const Boundary& shell, double epsilon);
}
#endif
