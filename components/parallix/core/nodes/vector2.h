/**
 * @file vector2.h
 * @brief Group two scalar coordinates produced by planar samplers.
 */

#ifndef PARALLIX_CORE_NODES_VECTOR2_H
#define PARALLIX_CORE_NODES_VECTOR2_H

#include "../ir/value.h"

namespace XOS::Parallix {

/**
 * @brief Borrow two recorded f32 components in the active graph.
 */
struct Vector2 {
    /**
     * @brief First coordinate or barycentric weight.
     */
    Value x_;

    /**
     * @brief Second coordinate or barycentric weight.
     */
    Value y_;
};

}  // namespace XOS::Parallix

#endif
