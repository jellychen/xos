/**
 * @file environment.h
 * @brief Diffuse irradiance and roughness-prefiltered reflections for scene lighting.
 */

#ifndef NXR_RENDER_SCENE_IBL_ENVIRONMENT_H
#define NXR_RENDER_SCENE_IBL_ENVIRONMENT_H

#include "../texture.h"
#include "environment-lobe.h"
#include "../../postprocess/post-capture.h"

#include <any>
#include <array>
#include <span>
#include <optional>

namespace XOS::Nerion {

class CubeRenderTarget;
class CubeTexture;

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
     * @brief Select the sharpest face size used when baking an authored environment.
     */
    enum class Resolution {
        /**
         * @brief Use up to 512 texels per face when the panorama provides enough detail.
         */
        AUTO,

        /**
         * @brief Limit faces to 256 texels while retaining the source's HDR range.
         */
        COMPACT,

        /**
         * @brief Prebake a separate 512- or 1024-texel sky for a 1K or 2K panorama respectively.
         * @details Lighting uses AUTO resolution. The detailed sky occupies at most 49 MiB
         * in shared upload storage and is uploaded only when used as a visible background.
         * Devices whose texture limit is smaller than the sky atlas use the lighting atlas.
         */
        DETAILED_SKY,

        /**
         * @brief Filter detailed skies by screen footprint when an HDR panorama is minified.
         * @details Box-filtered levels share one padded atlas with the sharp background.
         * Largest upload is under 73 MiB. Lighting and nonzero background blur use AUTO.
         */
        MIPMAPPED_SKY,
    };

    /**
     * @brief Choose the radiance convention used when importing a panorama from disk.
     */
    enum class HdrDecoding {
        /**
         * @brief Decode standard RGBE or reconstruct the full scene radiance from Ultra HDR.
         */
        FULL_RADIANCE,

        /**
         * @brief Match the default Three.js r187 loaders for RGBE or XMP Ultra HDR files.
         */
        THREE_JS_R187,
    };

    /**
     * @brief Generate a studio environment with large warm and cool light sources.
     */
    [[nodiscard]] static std::shared_ptr<const Environment> Studio();

    /**
     * @brief Prefilter an HDR panorama on the CPU. Call from an asset worker for large images.
     * @param size Panorama dimensions.
     * @param linearRGB Interleaved, top-down RGB floating-point texels.
     * @param resolution Maximum face detail and texture footprint policy.
     */
    [[nodiscard]] static std::shared_ptr<const Environment> FromEquirectangular(
        PixelSize              size,
        std::span<const float> linearRGB,
        Resolution             resolution = Resolution::AUTO);

    /**
     * @brief Load a prefiltered linear HDR cube without repeating the GGX convolution.
     * @param bytes Borrowed KTX2 file containing six UASTC HDR 4x4 faces per level.
     * @return Immutable environment for Scene::environment_ and Scene::background_environment_.
     * @details Use 256 or 512 texel faces down to 8 texels. The normalized mip index
     * must equal roughness * (2 - roughness). Ordinary box mipmaps are unsuitable.
     * Input uses the authored cube convention with X reversed relative to a live probe.
     * The original panorama is unavailable, so directional shadow sources are empty.
     * @throws std::runtime_error If KTX2 is disabled or the cube cannot be decoded.
     */
    [[nodiscard]] static std::shared_ptr<const Environment> FromPrefilteredKtx2(
        std::span<const std::uint8_t> bytes);

    /**
     * @brief Decode and prefilter a local Radiance HDR or sRGB-base Ultra HDR JPEG panorama.
     * @param path Local equirectangular environment image.
     * @param resolution Maximum face detail and texture footprint policy.
     * @return Owned prefiltered environment ready to assign to a Scene.
     */
    [[nodiscard]] static std::shared_ptr<const Environment> LoadHdr(
        const std::filesystem::path& path,
        Resolution                   resolution = Resolution::AUTO);

    /**
     * @brief Decode and prefilter an HDR panorama with an explicit radiance convention.
     * @param path Local equirectangular HDR image.
     * @param resolution Maximum face detail and texture footprint policy.
     * @param decoding Source radiance convention. THREE_JS_R187 targets the default half-float
     * output of Three.js r187 HDRLoader and the XMP path of UltraHDRLoader.
     * @return Owned prefiltered environment ready to assign to a Scene.
     */
    [[nodiscard]] static std::shared_ptr<const Environment>
    LoadHdr(const std::filesystem::path& path, Resolution resolution, HdrDecoding decoding);

    /**
     * @brief Borrow the RGBM or linear RGBA16F cube atlas shared by the graphics backends.
     * @return Immutable uploaded texture, or null for a renderer-local environment capture.
     * A uniform uploaded environment uses one texel.
     */
    [[nodiscard]] const std::shared_ptr<const Texture>& Atlas() const noexcept {
        return atlas_;
    }

    /**
     * @brief Borrow the sharpest CPU-accessible radiance atlas.
     * @param blurred Select the prefiltered atlas when a roughness band is needed.
     * @return Shared texture, or an empty handle for a live GPU capture.
     */
    [[nodiscard]] const std::shared_ptr<const Texture>& RadianceAtlas(bool blurred) const noexcept;

    /**
     * @brief Read the original radiance of a constant sky without atlas quantization.
     * @return Linear RGB for any constant panorama, empty for a directional environment.
     */
    [[nodiscard]] const std::optional<glm::vec3>& UniformRadiance() const noexcept {
        return uniform_radiance_;
    }

    /**
     * @brief Borrow significant HDR sources in decreasing order of integrated luminance.
     * @return Empty for captures, uniform skies and panoramas without concentrated sources.
     */
    [[nodiscard]] std::span<const Detail::EnvironmentLobe> ShadowSources() const noexcept {
        return {sources_.data(), source_count_};
    }

    /**
     * @brief Optional application data. Starts empty and is ignored by the renderer.
     * @details Assign through a shared const handle. Read with std::any_cast<T>(&user_data_).
     */
    mutable std::any user_data_{};

private:

    friend class CubeRenderTarget;
    friend class Detail::Compositor;

    /**
     * @brief Retain the computed textures for lazy GPU upload.
     * @param atlas Lighting atlas and portable background fallback.
     * @param detailedSky Optional high-resolution background with independent filtering.
     */
    explicit Environment(
        std::shared_ptr<const Texture> atlas,
        std::shared_ptr<const Texture> detailedSky = {});

    /**
     * @brief Identify a GPU environment captured and prefiltered by a CubeCamera.
     * @param capture Logical name for the atlas published separately by every renderer.
     */
    explicit Environment(PostCapture capture);

    /**
     * @brief Borrow the background binding appropriate for the device and filter.
     * @param maximumTextureExtent Maximum sampled texture width and height in texels.
     * @param blurred Whether the background needs the prefiltered radiance bands.
     * @return Shared sky binding reused across this environment's Views.
     */
    [[nodiscard]] const std::shared_ptr<const CubeTexture>& Background(
        int  maximumTextureExtent,
        bool blurred) const noexcept;

    /**
     * @brief Limit the extra shadow budget independently of the input resolution.
     */
    std::array<Detail::EnvironmentLobe, 3> sources_{};

    /**
     * @brief Number of populated entries starting at the front of sources_.
     */
    unsigned source_count_{};

    /**
     * @brief Mirror-to-diffuse cubemap levels. The last level also supplies cosine irradiance.
     */
    std::shared_ptr<const Texture> atlas_;

    /**
     * @brief Full-precision uniform sky used as the scene clear and primary ray miss color.
     */
    std::optional<glm::vec3> uniform_radiance_;

    /**
     * @brief Linear radiance atlas to resolve on the renderer consuming this environment.
     */
    std::optional<PostCapture> capture_;

    /**
     * @brief Private forward-shader binding for drawing this atlas as a sky.
     * @details Aliases the existing radiance source without another pixel array or GPU texture.
     */
    std::shared_ptr<const CubeTexture> background_binding_;

    /**
     * @brief Optional high-resolution sky atlas, independent of the lighting material bindings.
     */
    std::shared_ptr<const CubeTexture> detailed_background_binding_;

    /**
     * @brief Last box-filtered sky level, zero for the single-band and lighting-only policies.
     */
    int sky_last_mip_{};
};

}  // namespace XOS::Nerion
#endif
