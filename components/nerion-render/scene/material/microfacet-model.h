/**
 * @file microfacet-model.h
 * @brief Preserve the optical model chosen by the material graph.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_MICROFACET_MODEL_H
#define NXR_RENDER_SCENE_MATERIAL_MICROFACET_MODEL_H

#include <cstdint>

namespace XOS::Nerion {

/**
 * @brief Distinguish scattering laws with the same roughness and base color.
 * @details The three optical interfaces occupy bits five and six of the tracer flags.
 * Diffuse has a separate forward tag and uses the native diffuse lobe in the tracer.
 */
enum class MicrofacetModel : std::uint8_t {
    /**
     * @brief Native metallic-roughness material, including imported glTF.
     */
    STANDARD = 0,

    /**
     * @brief A colored reflection with constant Fresnel.
     */
    GLOSSY = 1,

    /**
     * @brief Weighted F82 metal and dielectric reflection above a diffuse layer.
     */
    PRINCIPLED = 2,

    /**
     * @brief Colored dielectric reflection and refraction at a boundary.
     */
    GLASS = 3,

    /**
     * @brief Graph diffuse uses Lambert in the forward pass and rough diffuse in path tracing.
     */
    DIFFUSE = 4,

    /**
     * @brief Cosine-weighted transmission with no change of medium.
     * @details Forward codes five through seven are single-scattering GGX variants.
     */
    TRANSLUCENT = 8,

    /**
     * @brief Refractive interface with a GGX distribution and no reflection lobe.
     */
    REFRACTION_GGX = 9,

    /**
     * @brief Refractive interface with Gaussian microfacet slopes.
     */
    REFRACTION_BECKMANN = 10,

    /**
     * @brief Uniform cone around the shading normal with an angular fade.
     */
    TOON_DIFFUSE = 11,

    /**
     * @brief Uniform cone around the mirror direction with an angular fade.
     */
    TOON_GLOSSY = 12,

    /**
     * @brief Non-scattering closure that removes primary-ray coverage.
     */
    HOLDOUT = 13,

    /**
     * @brief Multiple scattering by a layer of short fibers.
     */
    MICROFIBER = 14,

    /**
     * @brief Inverted Gaussian velvet distribution.
     */
    ASHIKHMIN = 15,

    /**
     * @brief Tinted Fresnel reflection and refraction with Gaussian slopes.
     */
    GLASS_BECKMANN = 16,

    /**
     * @brief Discrete transport to another point, without a local scattering density.
     */
    RAY_PORTAL = 17,
};

/**
 * @brief Identify an independent Sheen BSDF.
 * @param model Surface scattering law.
 * @return True for either fiber distribution.
 */
[[nodiscard]] constexpr bool IsSheen(MicrofacetModel model) noexcept {
    return model == MicrofacetModel::MICROFIBER || model == MicrofacetModel::ASHIKHMIN;
}

/**
 * @brief Select the angular cone scattering model of a graph Toon BSDF.
 * @param model Published scattering law.
 * @return True for either cone axis.
 */
[[nodiscard]] constexpr bool IsToon(MicrofacetModel model) noexcept {
    return model == MicrofacetModel::TOON_DIFFUSE || model == MicrofacetModel::TOON_GLOSSY;
}

/**
 * @brief Identify transmission-only boundaries, independently of microfacet distribution.
 * @param model Optical response selected by the shader graph.
 * @return Whether reflection and Fresnel attenuation are absent.
 */
[[nodiscard]] constexpr bool IsRefraction(MicrofacetModel model) noexcept {
    return model == MicrofacetModel::REFRACTION_GGX ||
           model == MicrofacetModel::REFRACTION_BECKMANN;
}

/**
 * @brief Identify graph surfaces with two dielectric lobes.
 * @param model Published optical response.
 * @return True for glass with either GGX or Beckmann slopes.
 */
[[nodiscard]] constexpr bool IsGlass(MicrofacetModel model) noexcept {
    return model == MicrofacetModel::GLASS || model == MicrofacetModel::GLASS_BECKMANN;
}

/**
 * @brief Identify closures that store the IOR in the second scalar channel.
 * @param model Published optical response.
 * @return True when a graph supplies both roughness and a relative index.
 */
[[nodiscard]] constexpr bool IsOpticalBoundary(MicrofacetModel model) noexcept {
    return IsRefraction(model) || IsGlass(model);
}

}  // namespace XOS::Nerion

#endif
