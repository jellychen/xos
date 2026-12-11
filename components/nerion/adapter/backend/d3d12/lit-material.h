/**
 * @file lit-material.h
 * @brief Pack the D3D12 forward lighting constants for one instance.
 */

#ifndef NXR_ADAPTER_D3D12_LIT_MATERIAL_H
#define NXR_ADAPTER_D3D12_LIT_MATERIAL_H

#include "../../draw.h"
#include "../../texture-uv.h"

#include <cstdint>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Fixed-layout world transform and surface inputs shared by lit mesh shader variants.
 */
struct LitMaterial {
    /**
     * @brief Maps consumed by regular lit draws before the two optical map slots.
     */
    static constexpr unsigned raster_map_count_ = 6;

    /**
     * @brief Normal, properties, occlusion, emission, specular intensity, tint, transmission
     * and thickness, in binding order.
     */
    static constexpr unsigned map_count_ = raster_map_count_ + 2;

    /**
     * @brief Coat strength, roughness and normal maps, in binding order.
     */
    static constexpr unsigned coat_map_count_ = 3;

    /**
     * @brief Local-to-world transform and inverse-transpose raster normal basis.
     */
    Matrix model_;
    Matrix normal_;

    /**
     * @brief Emission and alpha cutoff, and standard roughness, metalness, dielectric F0 and model.
     */
    glm::vec4 emission_;
    glm::vec4 surface_;

    /**
     * @brief RGB specular tint and strength for Standard, or specular color and exponent for Phong.
     */
    glm::vec4 specular_;

    /**
     * @brief Uniform opacity, flat-normal selection and mirrored-model flag.
     */
    glm::vec4 raster_;

    /**
     * @brief Normal XY scale, occlusion strength and object-space normal-map switch.
     */
    glm::vec4 map_parameters_;

    /**
     * @brief Active slots and independent affine UV transforms, in material binding order.
     */
    std::array<std::uint32_t, 8>      maps_;
    std::array<TextureUv, map_count_> coordinates_;

    /**
     * @brief Transmission amount, local thickness, IOR and inverse attenuation distance.
     */
    glm::vec4 volume_{};

    /**
     * @brief RGB attenuation color and the per-channel IOR spread.
     */
    glm::vec4 absorption_{};

    /**
     * @brief Converts local thickness into a world-space displacement along each axis.
     */
    glm::vec4 model_scale_{};

    /**
     * @brief Clearcoat weight and roughness followed by the coating normal-map XY scale.
     */
    glm::vec4 coat_{};

    /**
     * @brief Active coating texture slots and their independent UV transforms.
     */
    std::array<std::uint32_t, 4>           coat_maps_{};
    std::array<TextureUv, coat_map_count_> coat_coordinates_{};
};

static_assert(sizeof(LitMaterial) == 42 * 16);

/**
 * @brief Borrow the texture bindings from a published lit material without retaining copies.
 */
using LitMaps = std::array<const std::shared_ptr<const Texture>*, LitMaterial::map_count_>;

/**
 * @brief Borrow the optical coating's maps in fragment binding order.
 */
using CoatMaps = std::array<const std::shared_ptr<const Texture>*, LitMaterial::coat_map_count_>;

/**
 * @brief Canonical source identities for the eight shared surface descriptors.
 */
using CoreImageKey = std::array<std::uintptr_t, LitMaterial::map_count_>;

/**
 * @brief Collect the supported core maps in shader binding order.
 * @param material Published surface which has already passed UsesLighting.
 * @return Borrowed pointers. Null means the slot has no binding.
 */
LitMaps SurfaceMaps(const MeshMaterial& material) noexcept;

/**
 * @brief Get the active coating layer for an authored Standard material.
 * @param material Surface owned by the render snapshot.
 * @return Borrowed parameters when clearcoat contributes, or null.
 */
const MeshStandardParameters* ActiveClearcoat(const MeshMaterial& material) noexcept;

/**
 * @brief Borrow the maps contributing to the active clearcoat lobe.
 * @param material Standard parameters with a nonzero clearcoat factor.
 * @return Pointers in strength, roughness and tangent-normal order.
 */
CoatMaps ClearcoatMaps(const MeshStandardParameters& material) noexcept;

/**
 * @brief Identify the shared image table without including sampler state or UV transforms.
 * @param maps Borrowed surface bindings in shader order.
 * @return Key with zero for missing images and the unwrapped source address otherwise.
 */
CoreImageKey CoreImages(const LitMaps& maps) noexcept;

/**
 * @brief Select a supported forward material or report why its specific feature is unavailable.
 * @param material Published scene material used to record a mesh.
 * @return True for a supported lit mesh, false for standard unlit basic.
 */
bool UsesLighting(const MeshMaterial& material);

/**
 * @brief Pack shader inputs in GPU column order from the resolved scene packet.
 * @param draw Packet carrying the model and immutable material.
 * @param mirrored Whether the model reverses the input winding.
 * @param maps Map bindings taken from the same published material.
 * @param coat Parameters of the active clearcoat or null for ordinary surfaces.
 * @return Bytes copied into a frame-slot constant buffer.
 */
LitMaterial PackLighting(
    const Draw&                   draw,
    bool                          mirrored,
    const LitMaps&                maps,
    const MeshStandardParameters* coat);

}  // namespace XOS::Nerion::Detail::D3D
#endif
