/**
 * @file texture-atlas.h
 * @brief Bind an arbitrary set of material image sources within the forward pass texture budget.
 */

#ifndef NXR_RENDER_SVM_FORWARD_TEXTURE_ATLAS_H
#define NXR_RENDER_SVM_FORWARD_TEXTURE_ATLAS_H

#include "../../scene/texture.h"

#include <glm/vec3.hpp>

#include <array>
#include <span>
#include <unordered_map>

namespace XOS::Nerion::Detail {

/**
 * @brief Immutable source images or packed pages shared by multiple UV bindings.
 */
struct ForwardTextureAtlas {
    /**
     * @brief Create pages in the source encoding, retaining individual images when they fit.
     * @param images Unique immutable sources without coordinate overrides.
     * @throws std::length_error When the images exceed the forward texture budget.
     */
    explicit ForwardTextureAtlas(std::span<const std::shared_ptr<const Texture>> images);

    /**
     * @brief Four bindings shared by the ordinary and layered pipelines.
     */
    std::array<std::shared_ptr<const Texture>, 4> pages_{};

    /**
     * @brief Page index and top-left texel for each source in the owning cache key.
     */
    std::unordered_map<const Texture*, glm::ivec3> origins_;

    /**
     * @brief Submission number of the most recent use, for retiring stale pages.
     */
    std::uint64_t frame_{};
};

}

#endif
