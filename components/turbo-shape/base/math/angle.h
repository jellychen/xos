/**
 * @file angle.h
 * @brief Angle for geometry primitives.
 */

#ifndef TS_BASE_MATH_ANGLE_H
#define TS_BASE_MATH_ANGLE_H

#include "base/require.h"

namespace XOS::TS::Math {

/**
 * @brief Computes the angle to valid result for geometry.
 * @param angle Rotation or opening angle in radians.
 * @return Angle to valid.
 */
float AngleToValid(float angle);

}

#endif
