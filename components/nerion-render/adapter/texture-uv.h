/**
 * @file texture-uv.h
 * @brief Device-independent encoding for material UV transforms.
 */

#ifndef NXR_RENDER_ADAPTER_TEXTURE_UV_H
#define NXR_RENDER_ADAPTER_TEXTURE_UV_H

#include "../scene/texture.h"

#include <glm/vec4.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Two four-float rows shared by all vertex and fragment backends.
 */
using TextureUv = std::array<glm::vec4, 2>;

/**
 * @brief Match shader material slots in the C++ uniform packet.
 */
enum class TextureUvSlot : unsigned {
    BASE,
    PROPERTY,
    SURFACE,
    EMISSIVE,
    OCCLUSION,
    DISPLACEMENT,
    TRANSMISSION,
    THICKNESS,
    SPECULAR_INTENSITY,
    SPECULAR_COLOR,
    CLEARCOAT,
    CLEARCOAT_ROUGHNESS,
    CLEARCOAT_NORMAL,
    ANISOTROPY,
    IRIDESCENCE,
    IRIDESCENCE_THICKNESS,
    SHEEN_COLOR,
    SHEEN_ROUGHNESS,
    /**
     * @brief Independent coordinates for the diffuse roughness texture.
     */
    DIFFUSE_ROUGHNESS,
    COUNT,
};

/**
 * @brief Pack one map's coordinate transform and the geometry's alternate UV availability.
 * @param map Source or view selected by a material, or empty for identity UV0.
 * @param secondaryUvs Whether the geometry supplies a secondary coordinate stream.
 * @return Matched uniform and push constant representation.
 */
[[nodiscard]] inline TextureUv PackTextureUv(
    const std::shared_ptr<const Texture>& map,
    bool                                  secondaryUvs = true) noexcept {
    // A negative channel denotes identity UV0. Coordinate views only exist for nonidentity
    // bindings, so the common case can skip the affine transform without another pipeline.
    // Row Y's last lane still reports whether the vertex stream has secondary data.
    if (Texture::ImageSource(map) == map) {
        return {
            glm::vec4{1, 0, 0,                         -1},
            glm::vec4{0, 1, 0, secondaryUvs ? 1.0f : 0.0f}
        };
    }
    const auto& transform = map->UvTransform();
    return {
        glm::vec4{transform[0], transform[1], transform[2],               transform[3]},
        glm::vec4{transform[4], transform[5], transform[6], secondaryUvs ? 1.0f : 0.0f},
    };
}

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_TEXTURE_UV_H
