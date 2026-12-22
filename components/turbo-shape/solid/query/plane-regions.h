/**
 * @file plane-regions.h
 * @brief Describes planar region queries on a solid.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_PLANE_REGIONS_H
#define TS_SOLID_QUERY_PLANE_REGIONS_H

#include "parallel-face.h"
#include "planar-face-on.h"

#include <cstddef>

namespace XOS::TS::Solid {

/**
 * @brief Face groups relative to a reference plane.
 */
struct ParallelFaceSet {
    /**
     * @brief Parallel faces in snapshot order.
     */
    std::vector<ParallelFace> faces_;

    /**
     * @brief Counts of perpendicular walls and remaining oblique faces.
     */
    std::size_t walls_ = 0, other_ = 0;

    /**
     * @brief Distance resolution derived from the vertex bounds.
     */
    double tolerance_ = 0.;
};

}

#endif
