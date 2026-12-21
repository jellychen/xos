/**
 * @file layer.h
 * @brief Combine compatible closure inputs over a material UV domain.
 */

#ifndef NXR_NERION_RENDER_SVM_NODES_LAYER_H
#define NXR_NERION_RENDER_SVM_NODES_LAYER_H

#include "inputs.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Reduce a varying mixture of compatible closures to a material.
 * @param inputs Two surface inputs in the same tangent frame.
 * @param mask Scalar blend in the red channel of a baked texture.
 * @return New independently owned surface.
 * @throws std::domain_error For distinct scattering functions that cannot be merged.
 */
[[nodiscard]] MeshStandardMaterial MixLayers(const Inputs& inputs, const Texture& mask);

}

#endif
