/**
 * @file spatial-bin.h
 * @brief Counts primitive entries and exits across a spatial split plane.
 */

#ifndef TS_BASE_MATH_SPATIAL_AABB_SPATIAL_BIN_H
#define TS_BASE_MATH_SPATIAL_AABB_SPATIAL_BIN_H

#include "box.h"

namespace XOS::TS::Math3D::AABB {

/**
 * @brief Spatial bin for geometry.
 */
struct SpatialBin {
    /**
     * @brief Axis-aligned limits of the geometry.
     */
    Box bounds_;

    /**
     * @brief Enter.
     */
    int enter_ = 0;

    /**
     * @brief Exit.
     */
    int exit_ = 0;
};
}

#endif
