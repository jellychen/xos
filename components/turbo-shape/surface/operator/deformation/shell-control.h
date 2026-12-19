/**
 * @file shell-control.h
 * @brief Stores one absolute shell edit reference at the configured surface precision.
 */

#ifndef TS_SURFACE_OPERATOR_DEFORMATION_SHELL_CONTROL_H
#define TS_SURFACE_OPERATOR_DEFORMATION_SHELL_CONTROL_H

#include "surface/mesh.h"

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief Recomputes a displaced vertex from the original point on every drag.
 */
struct ShellControl {
    /**
     * @brief Handle on the front or back layer.
     */
    Vertex vertex_;

    /**
     * @brief Original position in model space.
     */
    glm::vec<3, Scalar> start_{0};

    /**
     * @brief Signed displacement per unit distance.
     */
    glm::vec<3, Scalar> normal_{1, 0, 1};
};

}

#endif
