/**
 * @file world-cache.h
 * @brief Cache a publication and its two ray-dependent closure roots.
 */

#ifndef NXR_RENDER_SVM_WORLD_CACHE_H
#define NXR_RENDER_SVM_WORLD_CACHE_H

#include "../shader/shader-node.h"
#include "../scene/ibl/world-lighting.h"
#include "../core/pixel-size.h"

#include <cstdint>
#include <utility>

namespace XOS::Nerion::Detail {

/**
 * @brief Per-editor state allocated on first successful world publication.
 * @details Only the resources in fields_ are shared with a scene.
 */
struct WorldCache {
    /**
     * @brief Closure identity and latest reachable edit after constant folding.
     */
    using Key = std::pair<ShaderNodeId, std::uint64_t>;

    /**
     * @brief Selected terminal and requested panorama dimensions.
     */
    ShaderNodeId root_{};
    PixelSize    size_{};

    /**
     * @brief Last checked editor epoch and maximum revision of the world dependencies.
     */
    std::uint64_t epoch_{}, revision_{};

    /**
     * @brief Effective camera and incident sources used for independent reuse.
     */
    Key background_{}, lighting_{};

    /**
     * @brief Sky and IBL retained together after successful prefiltering.
     */
    WorldLighting fields_;
};

}  // namespace XOS::Nerion::Detail

#endif
