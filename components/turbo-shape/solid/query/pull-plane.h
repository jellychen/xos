/**
 * @file pull-plane.h
 * @brief Counts coplanar faces on a parting plane.
 * @details C++20 adaptation of SolidCore pull_side. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_PULL_PLANE_H
#define TS_SOLID_QUERY_PULL_PLANE_H

#include <cstddef>

namespace XOS::TS::Solid {

/**
 * @brief Partition of matching faces by the sign of their outward normals.
 */
struct PullPlane {
    /**
     * @brief Total matches and the two strictly oriented subsets.
     */
    std::size_t count_ = 0, along_ = 0, against_ = 0;
};

}

#endif
