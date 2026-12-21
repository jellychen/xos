/**
 * @file occlusion-pass.h
 * @brief Fullscreen ambient obscurance, reflection and depth-guided filter operations.
 */

#ifndef NXR_RENDER_POSTPROCESS_PASS_OCCLUSION_PASS_H
#define NXR_RENDER_POSTPROCESS_PASS_OCCLUSION_PASS_H

#include "../../scene/texture.h"

#include <array>
#include <optional>

namespace XOS::Nerion::Detail {

/**
 * @brief Process a mesh-guided fullscreen stage alongside a native depth attachment.
 */
struct OcclusionPass {
    /**
     * @brief Normal guide, prior scalar image or scene radiance selected by the stage.
     */
    unsigned source_;

    /**
     * @brief Index of the attachment that owns the mesh guide depth.
     */
    unsigned depth_;

    /**
     * @brief Destination of the gather, filter, or diagnostic depth visualization.
     */
    unsigned target_;

    /**
     * @brief Projection, clip planes and stage selector, effect weights and optional GTAO box.
     */
    std::array<float, 32> controls_;

    /**
     * @brief Retained SSR receiver mask. Other stages reuse the normal guide binding.
     */
    std::optional<unsigned> selection_{};

    /**
     * @brief Separate normal image when SSR traces against the retained beauty depth.
     */
    std::optional<unsigned> normals_{};

    /**
     * @brief Linear device depth supplied by the caller instead of a depth attachment.
     */
    std::shared_ptr<const Texture> external_depth_{};

    /**
     * @brief View-space normals sharing the external depth's pixel grid.
     */
    std::shared_ptr<const Texture> external_normals_{};
};

}  // namespace XOS::Nerion::Detail
#endif
