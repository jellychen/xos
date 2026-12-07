/**
 * @file matrix.h
 * @brief Internal GLM matrix type shared by frame planning and backend uploads.
 */

#ifndef NXR_CORE_MATRIX_H
#define NXR_CORE_MATRIX_H

#include <glm/mat4x4.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Column-major 4x4 transform shared by scene math and shader uploads.
 */
using Matrix = glm::mat4;

}  // namespace XOS::Nerion::Detail
#endif
