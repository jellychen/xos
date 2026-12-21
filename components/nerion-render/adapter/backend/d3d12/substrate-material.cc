/**
 * @file substrate-material.cc
 * @brief Pack the optional substrate constants without touching ordinary forward materials.
 */

#include "substrate-material.h"

#include <algorithm>
#include <cmath>
#include <glm/common.hpp>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Use the core pipeline when the extra reflection and diffuse lobes are inactive.
 * @param material Borrowed immutable Standard parameters, or null.
 * @return True when any of the supported substrate lobes can contribute.
 */
bool HasSubstrate(const MeshStandardParameters* material) noexcept {
    return material &&
           (material->alpha_map_ || material->ForwardAnisotropy() > 0 ||
            material->diffuse_roughness_ > 0 || MaterialDataLayout::UsesFilm(*material) ||
            MaterialDataLayout::UsesSheen(*material));
}

/**
 * @brief Estimate descriptor demand without assembling the packed atlas in the preflight.
 * @param material Borrowed Standard parameters, or null for a classic surface.
 * @return True when this material adds a native or packed substrate image.
 */
bool HasSubstrateMaps(const MeshStandardParameters* material) noexcept {
    return material && (material->alpha_map_ ||
                        (material->ForwardAnisotropy() > 0 && material->anisotropy_map_) ||
                        (material->diffuse_roughness_ > 0 && material->diffuse_roughness_map_) ||
                        ((material->iridescence_map_ || material->iridescence_thickness_map_) &&
                         MaterialDataLayout::UsesFilm(*material)) ||
                        ((material->sheen_color_map_ || material->sheen_roughness_map_) &&
                         MaterialDataLayout::UsesSheen(*material)));
}

/**
 * @brief Avoid repacking two independent images into a software-filtered atlas.
 * @param layout Canonical image owners retained by the material.
 * @return A native pair only when all active maps can use the same sampler state.
 */
SubstratePair NativeSubstratePair(const MaterialDataLayout& layout) noexcept {
    if (layout.Direct()) {
        return {};
    }
    SubstratePair pair{};
    for (unsigned slot = 0; slot < MaterialDataLayout::COUNT; ++slot) {
        const auto* image = layout.Source(slot);
        if (!image) {
            continue;
        }
        if (!pair[0]) {
            pair[0] = image;
        } else if (*image != *pair[0]) {
            /*
             * Use the existing atlas for mixed samplers or three or more
             * owners. Neither case can be represented by the extra SRV.
             */
            if ((pair[1] && *pair[1] != *image) || (*image)->Sampling() != (*pair[0])->Sampling()) {
                return {};
            }
            pair[1] = image;
        }
    }
    return pair[1] ? pair : SubstratePair{};
}

/**
 * @brief Stage the optional scattering controls after the ordinary material block.
 * @param material Immutable Standard settings.
 * @param layout Packed image metadata borrowed from the current material.
 * @param secondary True if the draw geometry can sample non-primary UVs.
 * @return GPU-ready material constants.
 */
SubstrateMaterial SubstrateMaterial::Pack(
    const MeshStandardParameters& material,
    const MaterialDataLayout&     layout,
    bool                          secondary) {
    SubstrateMaterial result{};
    /*
     * The shared layout arranges texel regions and samplers. Keep each authored
     * binding here to preserve its UV set and transform even when images alias.
     */
    result.rows_    = layout.Rows();
    const auto pair = NativeSubstratePair(layout);
    if (pair[1]) {
        /*
         * Zero selects native filtering. A negative X offset is impossible
         * in a packed atlas and identifies the paired texture without new uniforms.
         */
        result.rows_[map_count_].x = 0;
        for (unsigned slot = 0; slot < map_count_; ++slot) {
            if (const auto* image = layout.Source(slot)) {
                result.rows_[slot].x = *image == *pair[1] ? -1.0f : 0.0f;
            }
        }
    }
    const std::array bindings{
        &material.anisotropy_map_,
        &material.iridescence_map_,
        &material.iridescence_thickness_map_,
        &material.sheen_color_map_,
        &material.sheen_roughness_map_,
        &material.diffuse_roughness_map_,
        &material.alpha_map_};
    static_assert(bindings.size() == map_count_);
    for (unsigned slot = 0; slot < bindings.size(); ++slot) {
        if (layout.Source(slot)) {
            result.coordinates_[slot] = PackTextureUv(*bindings[slot], secondary);
        }
    }
    /*
     * Compute the authored angle on the CPU. Leave rough diffuse unclamped
     * until the shader applies its red-channel multiplier.
     */
    if (material.ForwardAnisotropy() > 0) {
        const float strength = std::min(material.ForwardAnisotropy(), 1.0f);
        const float rotation = material.anisotropy_rotation_;
        result.scattering_.x = strength * std::cos(rotation);
        result.scattering_.y = strength * std::sin(rotation);
        result.scattering_.z = strength;
    }
    if (material.diffuse_roughness_ > 0) {
        result.scattering_.w = material.diffuse_roughness_;
    }
    if (layout.FilmEnabled()) {
        result.film_ = {
            std::min(material.iridescence_, 1.0f),
            std::max(material.iridescence_ior_, 1.0f),
            std::max(material.iridescence_thickness_min_, 0.0f),
            std::max(material.iridescence_thickness_max_, 0.0f)};
    }
    if (layout.SheenEnabled()) {
        const auto color = material.sheen_color_;
        result.sheen_    = glm::clamp(
            glm::vec4{color.r_, color.g_, color.b_, material.sheen_roughness_},
            glm::vec4{0},
            glm::vec4{1});
    }
    return result;
}

}  // namespace XOS::Nerion::Detail::D3D
