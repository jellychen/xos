/**
 * @file expression.h
 * @brief Evaluate scalar, color, vector and procedural shader nodes.
 */

#ifndef NXR_NERION_RENDER_SVM_NODES_EXPRESSION_H
#define NXR_NERION_RENDER_SVM_NODES_EXPRESSION_H

#include "inputs.h"

#include <glm/vec2.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Resolve one numeric operator for a single point of a surface.
 * @param inputs Frozen node with prior operand slots.
 * @param uv Coordinates from the primary texture channel.
 * @param forward Filter spectral inputs for the raster path.
 * @param direction World sampling direction, null for a surface evaluation.
 * @return Scalar, color or vector ready for downstream operations.
 * @throws std::domain_error For unbound resources or an unknown operation.
 */
[[nodiscard]] Operand EvaluateExpression(
    const Inputs&    inputs,
    glm::vec2        uv,
    bool             forward   = false,
    const glm::vec3* direction = nullptr);

/**
 * @brief Check if the operator reads UVs without an explicit coordinate link.
 * @param node Frozen operator.
 * @return Whether a texture evaluation is required in the absence of a coordinate input.
 */
[[nodiscard]] bool ReadsCoordinates(const ShaderNode& node) noexcept;

}

#endif
