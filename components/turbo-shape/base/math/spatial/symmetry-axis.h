/**
 * @file symmetry-axis.h
 * @brief Symmetry axis for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_SYMMETRY_AXIS_H
#define TS_BASE_MATH_SPATIAL_SYMMETRY_AXIS_H

#include "base/require.h"

namespace XOS::TS::Math3D {

/**
 * @brief Selects the symmetry axis used for geometry.
 */
enum class SymmetryAxis {
    /**
     * @brief No failure was detected.
     */
    NONE,

    /**
     * @brief X.
     */
    X,

    /**
     * @brief Y.
     */
    Y,

    /**
     * @brief Z.
     */
    Z,
};

}

#endif
