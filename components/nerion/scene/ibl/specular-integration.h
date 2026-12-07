/**
 * @file specular-integration.h
 * @brief Preintegrated GGX reflectance texture shared by graphics devices.
 */

#ifndef NXR_SCENE_IBL_SPECULAR_INTEGRATION_H
#define NXR_SCENE_IBL_SPECULAR_INTEGRATION_H

#include "../texture.h"

#include <array>
#include <cstdint>

namespace XOS::Nerion::Detail {

/**
 * @brief Integrate the Fresnel scale and bias over the GGX lobe on first use.
 * @return Linear texture sampled at {roughness, dot(normal, view)}.
 */
[[nodiscard]] const std::shared_ptr<const Texture>& SpecularIntegration();

/**
 * @brief Return the same 16 by 16 lookup as packed RGBA8 words for a shader uniform block.
 * @details Backends with a fixed fragment texture budget can borrow the normal lookup's slot
 * for a material map and read this table without changing the sampled GGX integrals.
 */
[[nodiscard]] const std::array<std::uint32_t, 256>& SpecularIntegrationWords();

}  // namespace XOS::Nerion::Detail
#endif
