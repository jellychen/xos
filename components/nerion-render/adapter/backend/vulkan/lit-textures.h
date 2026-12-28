/**
 * @file lit-textures.h
 * @brief Maps the public material slots onto Vulkan's forward shading descriptors.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_LIT_TEXTURES_H
#define NXR_RENDER_ADAPTER_VULKAN_LIT_TEXTURES_H

#include "../../../scene/ibl/specular-integration.h"
#include "../../../scene/material/surface.h"
#include "../../../svm/closure-set.h"
#include "../../../svm/forward/closure-lookup.h"

#include <array>

namespace XOS::Nerion::Detail {

/**
 * @brief Number of images in one lit material set, including the vertex displacement slot.
 */
inline constexpr unsigned vulkanLitMapCount = 15;

/**
 * @brief The only material texture accessed by the vertex shader.
 */
inline constexpr unsigned vulkanDisplacementMap = 9;

/**
 * @brief Sample binding shared by prefiltered lighting and classic environment cubes.
 */
inline constexpr unsigned vulkanEnvironmentMap = 6;

/**
 * @brief Return the shared identity texel for an absent material map.
 * @return Stable white texture used by both mesh and point descriptors.
 */
[[nodiscard]] inline const std::shared_ptr<const Texture>& VulkanWhiteTexture() {
    static const auto white = std::make_shared<const Texture>(Image{
        {1, 1},
        {255, 255, 255, 255}
    });
    return white;
}

/**
 * @brief Borrow the sampled textures shared by draws using one material snapshot and environment.
 * @param material Immutable material state retained by the frame.
 * @param environment Indirect light atlas selected by the view.
 * @param materialData Packed optional surface textures and parameters.
 * @param capturedCube Whether a rendered cube will replace the ordinary environment binding.
 * @return Texture references in the Vulkan fragment and vertex binding order.
 */
[[nodiscard]] inline auto VulkanLitMaps(
    const MeshMaterial&                   material,
    const std::shared_ptr<const Texture>& environment,
    const std::shared_ptr<const Texture>& materialData,
    bool                                  capturedCube) {
    const auto& white    = VulkanWhiteTexture();
    const auto* standard = material.Standard();
    const auto* phong    = material.Phong();
    const auto* lambert  = material.Diffuse();
    const auto* toon     = material.Toon();
    const auto* normal   = material.Normal();
    const auto* matcap   = material.Matcap();
    const auto* basic    = material.MappedUnlit() ? &material.unlit_ : nullptr;
    const auto& surface  = material.ForwardSurface();
    // Raw cubes and prefiltered scene irradiance share one cached descriptor.
    const auto& cube = standard ? environment : material.EnvironmentAtlas();
    std::array<const std::shared_ptr<const Texture>*, vulkanLitMapCount> maps{
        normal ? &white : &material.map_,
        standard                                    ? &standard->metallic_roughness_map_
        : phong                                     ? &phong->specular_map_
        : lambert                                   ? &lambert->ao_map_
        : matcap                                    ? &matcap->matcap_
        : basic && basic->ao_map_intensity_ != 0.0f ? &basic->ao_map_
                                                    : &white,
        surface.normal_map_ ? &surface.normal_map_ : &surface.bump_map_,
        &surface.emissive_map_,
        standard ? &standard->ao_map_ : &material.AlphaMap(),
        materialData ? &materialData : (standard ? &SpecularIntegration() : &white),
        cube                         ? &cube
        : (normal || matcap || toon) ? &white
                                     : &environment,
        standard                                           ? &standard->specular_intensity_map_
        : phong && phong->light_map_intensity_ != 0.0f     ? &phong->light_map_
        : lambert && lambert->light_map_intensity_ != 0.0f ? &lambert->light_map_
        : basic                                            ? &basic->light_map_
                                                           : &white,
        standard                                    ? &standard->specular_color_map_
        : phong && phong->ao_map_intensity_ != 0.0f ? &phong->ao_map_
        : toon                                      ? &toon->gradient_map_
        : lambert && (cube || capturedCube)         ? &lambert->specular_map_
        : basic && (cube || capturedCube)           ? &basic->specular_map_
                                                    : &white,
        &surface.displacement_map_,
        standard ? &standard->transmission_map_ : &white,
        standard ? &standard->thickness_map_ : &white,
        standard && standard->clearcoat_ > 0 ? &standard->clearcoat_map_ : &white,
        standard && standard->clearcoat_ > 0 ? &standard->clearcoat_roughness_map_ : &white,
        standard && standard->clearcoat_ > 0 ? &standard->clearcoat_normal_map_ : &white};
    if (standard && UsesClosureLookup(*standard)) {
        maps[8] = &ClosureLookup();
    }
    if (standard && standard->closures_) {
        const auto& images = standard->closures_->ForwardImages();
        for (std::size_t slot = 0; slot < images.size(); ++slot) {
            maps[slot] = &images[slot];
        }
    } else if (standard && standard->view_response_ && standard->view_response_->forward_image_) {
        maps[4] = &standard->view_response_->forward_image_;
    }
    for (auto& map : maps) {
        if (!*map) {
            map = &white;
        }
    }
    return maps;
}

}  // namespace XOS::Nerion::Detail
#endif
