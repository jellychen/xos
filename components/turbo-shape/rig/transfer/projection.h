/**
 * @file projection.h
 * @brief Limits spatial correspondence when an editor cannot supply source indices.
 */

#ifndef TS_RIG_TRANSFER_PROJECTION_H
#define TS_RIG_TRANSFER_PROJECTION_H

#include <cstdint>

namespace XOS::TS::Rig {

/**
 * @brief Bounds a nearest-triangle search in the original rest coordinate system.
 */
struct Projection {
    /**
     * @brief Maximum accepted distance in model units. Zero only permits coincident points.
     */
    double max_distance_ = 0;

    /**
     * @brief Reject distinct nearest locations within this distance of the best match.
     */
    double ambiguity_ = 0;

    /**
     * @brief Minimum dot product of target vertex and source triangle unit normals.
     */
    double min_alignment_ = 0;
};

}

#endif
