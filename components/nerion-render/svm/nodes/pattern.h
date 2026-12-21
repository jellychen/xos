/**
 * @file pattern.h
 * @brief Evaluate multi-output surface patterns at one shading point.
 */

#ifndef NXR_NERION_RENDER_SVM_NODES_PATTERN_H
#define NXR_NERION_RENDER_SVM_NODES_PATTERN_H

#include "inputs.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Evaluate a staggered brick pattern with optional soft edges.
 * @param inputs Material colors, sizes, joint profile and row settings.
 * @param point Coordinate including the texture scale.
 * @return Linear RGB and the fraction occupied by mortar.
 * @throws std::domain_error For invalid dimensions.
 */
[[nodiscard]] glm::vec4 BrickPattern(const Inputs& inputs, glm::vec3 point);

/**
 * @brief Evaluate a periodic texture using up to ten feedback steps.
 * @param inputs Scale, distortion and number of steps.
 * @param point Unscaled input coordinate.
 * @return Linear RGB followed by its arithmetic mean.
 */
[[nodiscard]] glm::vec4 MagicPattern(const Inputs& inputs, glm::vec3 point);

/**
 * @brief Blend a pair of scalar, vector or color inputs.
 * @param inputs Arguments and selected data type.
 * @return Typed value for the selected output.
 * @throws std::domain_error For inactive arguments.
 */
[[nodiscard]] Operand MixValues(const Inputs& inputs);

}

#endif
