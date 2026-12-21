/**
 * @file tensor.h
 * @brief Defines the exact row-major form of a NURBS patch.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SURFACE_TENSOR_H
#define TS_SOLID_SURFACE_TENSOR_H

#include "solid/nurbs/basis.h"

#include <array>
#include <vector>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Full tensor data exposed read-only by a validated surface.
 */
struct Tensor {
    /**
     * @brief U and V spaces respectively, each carrying degree, knots and count.
     */
    std::array<Basis, 2> basis_;

    /**
     * @brief Projective controls in rows, with U varying fastest.
     */
    std::vector<glm::dvec4> controls_;

    /**
     * @brief Local origin selected by the factory to protect derivatives on distant nets.
     */
    glm::dvec3 origin_{0.};
};

}

#endif
