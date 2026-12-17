/**
 * @file sah-split.h
 * @brief Sah split for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_AABB_SAH_SPLIT_H
#define TS_BASE_MATH_SPATIAL_AABB_SAH_SPLIT_H

#include "box.h"

namespace XOS::TS::Math3D::AABB::Detail {

/**
 * @brief BVH sah split for geometry.
 */
struct BvhSahSplit {
    /**
     * @brief Dim.
     */
    int dim_;

    /**
     * @brief Split.
     */
    float split_;

    /**
     * @brief Sah.
     */
    float sah_;

    /**
     * @brief Overlap.
     */
    float overlap_;
};
}

#endif
