/**
 * @file partial-vector.h
 * @brief Retain missing geometric components without feeding nonfinite coordinates to samplers.
 */

#ifndef NXR_NERION_RENDER_SVM_NODES_PARTIAL_VECTOR_H
#define NXR_NERION_RENDER_SVM_NODES_PARTIAL_VECTOR_H

#include <glm/vec3.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Carry a finite vector and the axes for which a geometric construction has no solution.
 */
struct PartialVector {
    /**
     * @brief Scene-linear components, zero where the corresponding coordinate is undefined.
     */
    glm::vec3 value_{};

    /**
     * @brief Bits zero through two mark undefined X, Y and Z coordinates respectively.
     */
    unsigned missing_{};
};

}

#endif
