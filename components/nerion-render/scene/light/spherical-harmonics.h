/**
 * @file spherical-harmonics.h
 * @brief The radiance coefficients consumed by a diffuse LightProbe.
 */

#ifndef NXR_RENDER_SCENE_LIGHT_SPHERICAL_HARMONICS_H
#define NXR_RENDER_SCENE_LIGHT_SPHERICAL_HARMONICS_H

#include "../../core/vec3.h"

#include <array>

namespace XOS::Nerion {

/**
 * @brief Store the three lowest real spherical harmonic bands in Three.js order.
 * @details Assign authored or device-estimated coefficients, then pass this value to LightProbe.
 */
struct SphericalHarmonics3 {
    /**
     * @brief Signed linear RGB radiance in basis order 1, y, z, x, xy, yz, 3z²−1, xz, x²−y².
     * @details Values are coefficients in the normalized basis, before diffuse convolution.
     */
    std::array<Vec3, 9> coefficients_{};
};

}  // namespace XOS::Nerion
#endif
