/**
 * @file near-pair.h
 * @brief Reports close controls outside declared seams and crease runs.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_NET_NEAR_PAIR_H
#define TS_SOLID_NET_NEAR_PAIR_H

#include "control-net.h"

namespace XOS::TS::Solid {

/**
 * @brief Two distinct controls close relative to the median grid spacing.
 */
struct NearPair {
    /**
     * @brief Lexicographically ordered control indices.
     */
    NetIndex a_{}, b_{};

    /**
     * @brief Euclidean separation.
     */
    double distance_ = 0.;

    /**
     * @brief Proposed common position.
     */
    glm::dvec3 midpoint_{};

    /**
     * @brief Polynomial displacement bound, absent for a rational surface.
     */
    std::optional<double> join_bound_;
};

}

#endif
