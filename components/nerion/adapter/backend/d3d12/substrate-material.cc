/**
 * @file substrate-material.cc
 * @brief Pack the optional substrate constants without touching ordinary forward materials.
 */

#include "substrate-material.h"

#include <algorithm>
#include <glm/common.hpp>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Avoid assembling packed maps for models that have no film or fiber contribution.
 * @param material Borrowed immutable Standard parameters, or null.
 * @return True when any of the supported substrate lobes can contribute.
 */
bool HasSubstrate(const MeshStandardParameters* material) noexcept {
    return material &&
           (MaterialDataLayout::UsesFilm(*material) || MaterialDataLayout::UsesSheen(*material));
}

/**
 * @brief Stage active film and sheen data after the ordinary material block.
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
    result.rows_ = layout.Rows();
    const std::array bindings{
        &material.iridescence_map_,
        &material.iridescence_thickness_map_,
        &material.sheen_color_map_,
        &material.sheen_roughness_map_};
    for (unsigned slot = 0; slot < bindings.size(); ++slot) {
        if (layout.Source(MaterialDataLayout::FILM + slot)) {
            result.coordinates_[slot] = PackTextureUv(*bindings[slot], secondary);
        }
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
