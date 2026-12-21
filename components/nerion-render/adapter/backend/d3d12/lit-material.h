/**
 * @file lit-material.h
 * @brief Pack the D3D12 forward lighting constants for one instance.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_LIT_MATERIAL_H
#define NXR_RENDER_ADAPTER_D3D12_LIT_MATERIAL_H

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
     * @brief Fragment map slots preceding the separately addressed vertex height.
     */
    static constexpr unsigned map_count_ = raster_map_count_ + 2;

    /**
     * @brief The vertex height is appended to the core descriptor tuple and has its own sampler.
     */
    static constexpr unsigned height_slot_ = map_count_;

    /**
     * @brief A second native substrate map shares the primary sampler and core SRV table.
     */
    static constexpr unsigned paired_slot_   = height_slot_ + 1;
    static constexpr unsigned binding_count_ = paired_slot_ + 1;

    /**
     * @brief The native table adds one shared lighting descriptor after the material maps.
     */
    static constexpr unsigned descriptor_count_ = binding_count_ + 1;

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
     * @brief Emission and cutoff, then material factors and model. Classic uses surface X for
     * baked irradiance gain, while Standard uses it for roughness.
     */
    glm::vec4 emission_;
    glm::vec4 surface_;

    /**
     * @brief RGB specular tint and strength for Standard, or specular color and exponent for Phong.
     */
    glm::vec4 specular_;

    /**
     * @brief Uniform opacity, flat-normal selection, winding and transparency.
     * @details The second component is negative for edges, zero for smooth surfaces
     * and positive for flat shading. Winding is zero for regular models, positive for mirrored
     * triangles and negative for mirrored wireframes, whose normals need no face flip.
     */
    glm::vec4 raster_;

    /**
     * @brief Normal XY scale or height scale in X, AO strength in Z, and detail mode in W.
     * @details W selects tangent normal (0), object-space normal (1) or height gradient (2).
     */
    glm::vec4 map_parameters_;

    /**
     * @brief Active slots and independent affine UV transforms, in material binding order.
     */
    std::array<std::uint32_t, 8> maps_;
    /**
     * @brief Four angular inputs shared by all forward lighting variants.
     */
    std::array<glm::vec4, ViewResponse::COUNT * 3> angular_{};

    /**
     * @brief Independent transforms for each bound material map.
     */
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

static_assert(sizeof(LitMaterial) == 54 * 16);

/**
 * @brief Size of the constant prefix used by forward draws without optical layers or height.
 */
inline constexpr auto kLitRasterBytes =
    offsetof(LitMaterial, coordinates_) + LitMaterial::raster_map_count_ * sizeof(TextureUv);

/**
 * @brief Borrow the texture bindings from a published lit material without retaining copies.
 */
using LitMaps = std::array<const std::shared_ptr<const Texture>*, LitMaterial::binding_count_>;

/**
 * @brief Borrow the optical coating's maps in fragment binding order.
 */
using CoatMaps = std::array<const std::shared_ptr<const Texture>*, LitMaterial::coat_map_count_>;

/**
 * @brief Canonical source identities for the shared surface and vertex image descriptors.
 */
using CoreImageKey = std::array<std::uintptr_t, LitMaterial::binding_count_>;

/**
 * @brief Collect the supported core maps in shader binding order.
 * @param material Published surface which has already passed UsesForwardSurface.
 * @param cubeActive Whether a classic cube samples the optional red strength map.
 * @return Borrowed pointers. Null means the slot has no binding.
 * @throws std::length_error When a closure table exceeds the texture budget.
 */
LitMaps SurfaceMaps(const MeshMaterial& material, bool cubeActive = false);

/**
 * @brief Borrow the surface input occupying the normal texture slot.
 * @param material Material whose normal map takes priority over its height map.
 * @return Authored texture handle or the material's empty height handle.
 */
const std::shared_ptr<const Texture>& SurfaceDetail(const MeshMaterial& material) noexcept;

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
 * @return True when the mesh needs the complete forward vertex layout.
 */
bool UsesForwardSurface(const MeshMaterial& material);

/**
 * @brief Pack displacement scale, bias and the height image's affine UV rows.
 * @param surface Material with a nonnull displacement texture.
 * @param secondary Whether the geometry supplies UV1 through UV3.
 * @return Three GPU rows in vertex shader order.
 */
std::array<glm::vec4, 3> PackVertexHeight(const MeshLitParameters& surface, bool secondary);

/**
 * @brief Pack shader inputs in GPU column order from the resolved scene packet.
 * @param draw Packet carrying the model and immutable material.
 * @param mirrored Whether the model reverses the input winding.
 * @param maps Map bindings taken from the same published material.
 * @param coat Parameters of the active clearcoat or null for ordinary surfaces.
 * @return Bytes copied into a frame-slot constant buffer.
 * @throws std::domain_error If a standalone program cannot reserve its instruction binding.
 */
LitMaterial PackLighting(
    const Draw&                   draw,
    bool                          mirrored,
    const LitMaps&                maps,
    const MeshStandardParameters* coat);

}  // namespace XOS::Nerion::Detail::D3D
#endif
