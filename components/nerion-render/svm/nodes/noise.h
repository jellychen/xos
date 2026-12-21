/**
 * @file noise.h
 * @brief Sample spatial noise for procedural materials.
 */

#ifndef NXR_NERION_RENDER_SVM_NODES_NOISE_H
#define NXR_NERION_RENDER_SVM_NODES_NOISE_H

#include "inputs.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Evaluate scalar and optional independent color sequences at a point.
 * @param point Spatial sample with W in the last component.
 * @param dimensions Active axes, one through four.
 * @param color Whether RGB is consumed.
 * @return Color and scalar value.
 */
[[nodiscard]] glm::vec4 WhitePattern(glm::vec4 point, int dimensions, bool color) noexcept;

/**
 * @brief Combine continuous signed gradient fields using fractional octave control.
 * @param inputs Noise or wave node with amplitude and frequency controls.
 * @param point Scaled input coordinates.
 * @param distortion Displacement magnitude before octave evaluation.
 * @param color Whether to generate the two extra independent channels.
 * @return Three linear noise channels followed by the primary scalar.
 * @throws std::domain_error For nonfinite detail or unresolved input bindings.
 */
[[nodiscard]] glm::vec4
GradientPattern(const Inputs& inputs, glm::vec4 point, float distortion, bool color);

}

#endif
