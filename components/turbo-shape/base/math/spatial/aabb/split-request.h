/**
 * @file split-request.h
 * @brief Split request for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_AABB_SPLIT_REQUEST_H
#define TS_BASE_MATH_SPATIAL_AABB_SPLIT_REQUEST_H

#include "box.h"

namespace XOS::TS::Math3D::AABB::Detail {

/**
 * @brief BVH split request for geometry.
 */
template <class Node>
struct BvhSplitRequest {
    /**
     * @brief Startidx.
     */
    int startidx_ = 0;

    /**
     * @brief Numprims.
     */
    int numprims_ = 0;

    /**
     * @brief Pointer to the ptr.
     */
    Node** ptr_ = nullptr;

    /**
     * @brief Axis-aligned limits of the geometry.
     */
    Box bounds_;

    /**
     * @brief Centroid bounds.
     */
    Box centroid_bounds_;

    /**
     * @brief Current refinement level.
     */
    int level_;

    /**
     * @brief Zero-based element index.
     */
    int index_ = 0;
};
}

#endif
