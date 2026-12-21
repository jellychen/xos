/**
 * @file gabor.h
 * @brief Complex sparse-convolution texture signals.
 */

#ifndef NXR_RENDER_BACKEND_NATIVE_GABOR_H
#define NXR_RENDER_BACKEND_NATIVE_GABOR_H

#include "inputs.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Sum oriented Hann-windowed Gaussian waves around one point.
 * @param inputs Gabor settings and linked scalar or direction signals.
 * @param point Texture coordinates after scaling into lattice cells.
 * @return Value, wrapped phase and intensity in XYZ order.
 * @throws std::domain_error For unresolved inputs or nonfinite coordinates.
 */
[[nodiscard]] glm::vec3 GaborPattern(const Inputs& inputs, glm::vec3 point);

}  // namespace XOS::Nerion::Detail

#endif
