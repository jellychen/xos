/**
 * @file probe.h
 * @brief Scene-wide diffuse irradiance from baked spherical harmonics.
 */

#ifndef NXR_RENDER_SCENE_LIGHT_PROBE_H
#define NXR_RENDER_SCENE_LIGHT_PROBE_H

#include "spherical-harmonics.h"
#include "../object-3d.h"

#include <memory>

namespace XOS::Nerion {

class CubeTexture;

/**
 * @brief Add to a Scene to supply world-space diffuse irradiance to visible lit materials.
 * @details Transforms have no effect on the coefficients. The camera's layer mask controls
 * whether this probe participates in the View's lighting.
 */
class LightProbe final : public Object3D {
public:

    /**
     * @brief Create a probe with caller-supplied radiance or zero-initialized coefficients.
     * @param sh Linear RGB radiance in world-space spherical harmonic order.
     * @param intensity Multiplier applied to irradiance during View collection.
     */
    explicit LightProbe(const SphericalHarmonics3& sh = {}, float intensity = 1) noexcept
        : sh_(sh), intensity_(intensity) {
    }

    /**
     * @brief Bake the source cube into a probe ready for Scene::Add.
     * @param cube Loaded cube in Three.js face order. Source RGB is decoded to linear light.
     * @param intensity Multiplier applied after the bake.
     * @return Shared scene node with independent coefficients. The source cube may be released.
     * @throws std::invalid_argument If the cube only has renderer-local GPU faces.
     * @details Call on an asset worker for large cubes. The CPU projection is independent of
     * the renderer, and alpha and atlas padding play no part in radiance integration.
     */
    [[nodiscard]] static std::shared_ptr<LightProbe> FromCubeTexture(
        const CubeTexture& cube,
        float              intensity = 1);

    /**
     * @brief World-space radiance coefficients. Edit between frames to update the probe.
     */
    SphericalHarmonics3 sh_;

    /**
     * @brief Irradiance multiplier. Zero disables this probe.
     */
    float intensity_;
};

}  // namespace XOS::Nerion
#endif
