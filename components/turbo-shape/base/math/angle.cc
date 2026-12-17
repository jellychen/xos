/**
 * @file angle.cc
 * @brief Angle for geometry primitives.
 */

#include "angle.h"

namespace XOS::TS::Math {

/**
 * @brief Computes the angle to valid result for geometry.
 * @param angle Rotation or opening angle in radians.
 * @return Angle to valid.
 */
float AngleToValid(float angle) {
    auto r = angle - (int)floorf(angle / 360.0f) * 360;
    if (XOS::TS::Base::IsZero(r) && !XOS::TS::Base::IsZero(angle)) {
        return 360;
    }

    return r;
}

}
