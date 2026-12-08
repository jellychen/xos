/**
 * @file environment.h
 * @brief Diffuse irradiance and roughness-prefiltered reflections for scene lighting.
 */

#ifndef NXR_SCENE_IBL_ENVIRONMENT_H
#define NXR_SCENE_IBL_ENVIRONMENT_H

#include "../texture.h"
#include "../../postprocess/post-capture.h"

#include <optional>

namespace XOS::Nerion {

class CubeRenderTarget;
namespace Detail {
class Compositor;
}

/**
 * @brief Assign a reusable prefiltered environment to Scene::environment_.
 * @details PBR materials use diffuse and specular lighting. Lambert and Phong use diffuse
 * irradiance when their own environment cube is unset.
 */
class Environment final {
public:

    /**
     * @brief Generate a studio environment with large warm and cool light sources.
     */
    [[nodiscard]] static std::shared_ptr<const Environment> Studio();

    /**
     * @brief Prefilter an HDR panorama on the CPU. Call from an asset worker for large images.
     * @param size Panorama dimensions.
     * @param linearRGB Interleaved, top-down RGB floating-point texels.
     */
    [[nodiscard]] static std::shared_ptr<const Environment> FromEquirectangular(
        PixelSize              size,
        std::span<const float> linearRGB);

    /**
     * @brief Decode and prefilter a local Radiance HDR panorama.
     */
    [[nodiscard]] static std::shared_ptr<const Environment> LoadHdr(
        const std::filesystem::path& path);

    /**
     * @brief Borrow the linear RGBM cube atlas shared by the graphics backends.
     * @return Immutable uploaded texture, or null for a renderer-local environment capture.
     * A uniform uploaded environment uses one texel.
     */
    [[nodiscard]] const std::shared_ptr<const Texture>& Atlas() const noexcept {
        return atlas_;
    }

private:

    friend class CubeRenderTarget;
    friend class Detail::Compositor;

    /**
     * @brief Retain the computed texture for lazy GPU upload.
     */
    explicit Environment(std::shared_ptr<const Texture> atlas);

    /**
     * @brief Identify a GPU environment captured and prefiltered by a CubeCamera.
     * @param capture Logical name for the atlas published separately by every renderer.
     */
    explicit Environment(PostCapture capture);

    /**
     * @brief Mirror-to-diffuse cubemap levels. The last level also supplies cosine irradiance.
     */
    std::shared_ptr<const Texture> atlas_;

    /**
     * @brief Linear radiance atlas to resolve on the renderer consuming this environment.
     */
    std::optional<PostCapture> capture_;
};

}  // namespace XOS::Nerion
#endif
