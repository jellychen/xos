/**
 * @file parallel-face.h
 * @brief Describes a face projected along the query normal.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_PARALLEL_FACE_H
#define TS_SOLID_QUERY_PARALLEL_FACE_H

#include "solid/construct/region.h"

namespace XOS::TS::Solid {

/**
 * @brief Projected contours of a parallel face.
 */
struct ParallelFace {
    /**
     * @brief Projected regions at the reference plane.
     */
    std::vector<Region> regions_;

    /**
     * @brief Signed normal distance from the reference origin.
     */
    double level_;

    /**
     * @brief Whether the outward normal follows the reference normal.
     */
    bool up_;
};

}

#endif
