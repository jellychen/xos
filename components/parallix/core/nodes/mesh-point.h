/**
 * @file mesh-point.h
 * @brief Retain mesh point results as typed graph expressions.
 */

#ifndef PARALLIX_CORE_NODES_MESH_POINT_H
#define PARALLIX_CORE_NODES_MESH_POINT_H

#include "../ir/value.h"

namespace XOS::Parallix {

/**
 * @brief Snapshot one closest or furthest point query.
 */
struct MeshPoint {
    /**
     * @brief True when a non-sliver triangle satisfies the strict distance bound.
     */
    Value hit_;

    /**
     * @brief Original triangle index or UINT32_MAX on a miss.
     */
    Value face_;

    /**
     * @brief Weight of the first vertex, zero on a miss.
     */
    Value u_;

    /**
     * @brief Weight of the second vertex, zero on a miss.
     */
    Value v_;

    /**
     * @brief Unsigned distance or the supplied bound on a miss.
     */
    Value distance_;

    /**
     * @brief Inside (-1), outside (+1), or zero for misses and unsigned queries.
     */
    Value sign_;
};

}  // namespace XOS::Parallix

#endif
