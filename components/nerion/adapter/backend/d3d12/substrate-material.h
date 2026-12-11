/**
 * @file substrate-material.h
 * @brief Optional D3D12 material constants for thin-film and fiber reflection.
 */

#ifndef NXR_ADAPTER_D3D12_SUBSTRATE_MATERIAL_H
#define NXR_ADAPTER_D3D12_SUBSTRATE_MATERIAL_H

#include "../../material-data-layout.h"
#include "../../texture-uv.h"

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Append these constants to the full LitMaterial only for the substrate variant.
 */
struct SubstrateMaterial {
    /**
     * @brief Number of supported transforms, from film intensity through sheen roughness.
     */
    static constexpr unsigned map_count_ = 4;

    /**
     * @brief Thin-film coverage, IOR and thickness range in nanometers.
     */
    glm::vec4 film_{};

    /**
     * @brief Linear RGB fiber reflectance and perceptual sheen roughness.
     */
    glm::vec4 sheen_{};

    /**
     * @brief Addressing of every packed region, followed by the enabled binding transforms.
     */
    std::array<glm::vec4, MaterialDataLayout::row_count_> rows_;
    std::array<TextureUv, map_count_>                     coordinates_{};

    /**
     * @brief Pack the uniform factors and per-binding UVs for the active substrate shader.
     * @param material Authored parameters of the current draw.
     * @param layout Image layout retained while neighboring instances reuse the same material.
     * @param secondary Whether the current geometry provides UVs beyond its primary coordinates.
     * @return Optional constant-buffer suffix in the HLSL's register order.
     */
    static SubstrateMaterial
    Pack(const MeshStandardParameters& material, const MaterialDataLayout& layout, bool secondary);
};

static_assert(MaterialDataLayout::COUNT == 7 && sizeof(SubstrateMaterial) == 19 * 16);

/**
 * @brief Check whether the film or fiber layer needs the extended fragment shader.
 * @param material Published Standard parameters or null for a different material model.
 * @return True when the rough fiber lobe or positive-thickness film is visible.
 */
bool HasSubstrate(const MeshStandardParameters* material) noexcept;

}  // namespace XOS::Nerion::Detail::D3D
#endif
