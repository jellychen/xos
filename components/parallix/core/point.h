/**
 * @file point.h
 * @brief Share Cartesian coordinates across host spatial resources.
 */

#ifndef PARALLIX_CORE_POINT_H
#define PARALLIX_CORE_POINT_H

#include <array>

namespace XOS::Parallix {

/**
 * @brief Cartesian point in a common coordinate system.
 */
using Point3 = std::array<float, 3>;

/**
 * @brief Double-precision Cartesian position, without narrowing at upload.
 */
using Point3d = std::array<double, 3>;

}  // namespace XOS::Parallix

#endif
