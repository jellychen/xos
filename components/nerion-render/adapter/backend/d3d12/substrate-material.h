/**
 * @file substrate-material.h
 * @brief Optional D3D12 material constants for the substrate's extra PBR lobes.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SUBSTRATE_MATERIAL_H
#define NXR_RENDER_ADAPTER_D3D12_SUBSTRATE_MATERIAL_H

#include "../../material-data-layout.h"
#include "lit-material.h"

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Borrowed image owners for a native two-image substrate.
 */
using SubstratePair = std::array<const std::shared_ptr<const Texture>*, 2>;

/**
 * @brief Select two images that can share one hardware sampler.
 * @param layout Active map sources, including aliases with independent UV transforms.
 * @return Two borrowed owners, or two nulls for the default single-image or atlas path.
 */
[[nodiscard]] SubstratePair NativeSubstratePair(const MaterialDataLayout& layout) noexcept;

/**
 * @brief Append these constants to the full LitMaterial only for the substrate variant.
 */
struct SubstrateMaterial {
    /**
     * @brief Number of transforms in shared MaterialDataLayout order, including coverage.
     */
    static constexpr unsigned map_count_ = MaterialDataLayout::COUNT;

    /**
     * @brief Thin-film coverage, IOR and thickness range in nanometers.
     */
    glm::vec4 film_{};

    /**
     * @brief Linear RGB fiber reflectance and perceptual sheen roughness.
     */
    glm::vec4 sheen_{};

    /**
     * @brief Strength-weighted brush rotation in XY, anisotropy in Z and rough diffuse in W.
     */
    glm::vec4 scattering_{};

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

static_assert(MaterialDataLayout::COUNT == 7 && sizeof(SubstrateMaterial) == 26 * 16);

/**
 * @brief Append lit vertex height beyond every fragment layout, including the full substrate.
 */
inline constexpr auto kLitHeightOffset = sizeof(LitMaterial) + sizeof(SubstrateMaterial);

/**
 * @brief Check whether the extra scattering lobes need the extended fragment shader.
 * @param material Published Standard parameters or null for a different material model.
 * @return True when rough diffuse, anisotropy, sheen or thin-film interference may contribute.
 */
bool HasSubstrate(const MeshStandardParameters* material) noexcept;

/**
 * @brief Count a single image binding when an active extra lobe samples one or more maps.
 * @param material Published Standard parameters or null for a different material model.
 * @return True for a native or packed map instead of the shared fallback descriptor.
 */
bool HasSubstrateMaps(const MeshStandardParameters* material) noexcept;

}  // namespace XOS::Nerion::Detail::D3D
#endif
