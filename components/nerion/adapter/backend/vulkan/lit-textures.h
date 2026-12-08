/**
 * @file lit-textures.h
 * @brief Maps the public material slots onto Vulkan's forward shading descriptors.
 */

#ifndef NXR_ADAPTER_VULKAN_LIT_TEXTURES_H
#define NXR_ADAPTER_VULKAN_LIT_TEXTURES_H

#include "../../draw.h"
#include "../../../scene/ibl/specular-integration.h"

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
 * @brief Return the shared identity texel for an absent material map.
 * @return Stable white texture used by both mesh and point descriptors.
 */
[[nodiscard]] inline const std::shared_ptr<const Texture>& VulkanWhiteTexture() {
    static const auto white = std::make_shared<const Texture>(Image{{1, 1}, {255, 255, 255, 255}});
    return white;
}

/**
 * @brief Borrow all sampled textures for a lit draw in shader binding order.
 */
[[nodiscard]] inline auto VulkanLitMaps(
    const Draw&                           draw,
    const std::shared_ptr<const Texture>& environment,
    const std::shared_ptr<const Texture>& materialData) {
    const auto&       white    = VulkanWhiteTexture();
    const auto*       standard = draw.material_.Standard();
    const auto*       phong    = draw.material_.Phong();
    const auto*       lambert  = draw.material_.Diffuse();
    const auto*       toon     = draw.material_.Toon();
    const auto*       normal   = draw.material_.Normal();
    const auto*       matcap   = draw.material_.Matcap();
    const auto*       basic    = draw.material_.MappedUnlit() ? &draw.material_.unlit_ : nullptr;
    const auto&       surface  = draw.material_.ForwardSurface();
    // Raw cubes and prefiltered scene irradiance share one cached descriptor.
    const auto&       cube = standard ? environment : draw.material_.EnvironmentAtlas();
    std::array<const std::shared_ptr<const Texture>*, vulkanLitMapCount> maps{
        normal ? &white : &draw.material_.map_,
        standard ? &standard->metallic_roughness_map_ : phong ? &phong->specular_map_
                 : lambert ? &lambert->ao_map_ : matcap ? &matcap->matcap_
                 : basic && basic->ao_map_intensity_ != 0.0f ? &basic->ao_map_ : &white,
        surface.normal_map_ ? &surface.normal_map_ : &surface.bump_map_,
        &surface.emissive_map_,
        standard ? &standard->ao_map_ : &draw.material_.AlphaMap(),
        materialData ? &materialData : (standard ? &SpecularIntegration() : &white),
        cube ? &cube : (normal || matcap || toon) ? &white : &environment,
        standard ? &standard->specular_intensity_map_
                 : phong && phong->light_map_intensity_ != 0.0f ? &phong->light_map_
                 : lambert && lambert->light_map_intensity_ != 0.0f ? &lambert->light_map_
                 : basic ? &basic->light_map_
                 : &white,
        standard ? &standard->specular_color_map_
                 : phong && phong->ao_map_intensity_ != 0.0f ? &phong->ao_map_
                 : toon ? &toon->gradient_map_
                 : lambert && cube ? &lambert->specular_map_
                 : &white,
        &surface.displacement_map_,
        standard ? &standard->transmission_map_ : &white,
        standard ? &standard->thickness_map_ : &white,
        standard && standard->clearcoat_ > 0 ? &standard->clearcoat_map_ : &white,
        standard && standard->clearcoat_ > 0 ? &standard->clearcoat_roughness_map_ : &white,
        standard && standard->clearcoat_ > 0 ? &standard->clearcoat_normal_map_ : &white};
    for (auto& map : maps) {
        if (!*map) {
            map = &white;
        }
    }
    return maps;
}

}  // namespace XOS::Nerion::Detail
#endif
