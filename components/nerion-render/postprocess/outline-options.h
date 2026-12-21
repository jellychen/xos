/**
 * @file outline-options.h
 * @brief Configures selected-object outlines for the SceneView effect stack.
 */

#ifndef NXR_RENDER_POSTPROCESS_OUTLINE_OPTIONS_H
#define NXR_RENDER_POSTPROCESS_OUTLINE_OPTIONS_H

#include "../core/color.h"

#include <memory>
#include <vector>

namespace XOS::Nerion {

class Object3D;
class Texture;

/**
 * @brief Configure Three.js OutlinePass using scene nodes and linear edge colors.
 */
struct OutlineOptions {
    /**
     * @brief Selected meshes or groups. Expired nodes contribute no silhouette.
     */
    std::vector<std::weak_ptr<const Object3D>> selected_;

    /**
     * @brief Linear RGB of edges with at least one visible neighboring mask texel.
     */
    Color visible_edge_color_{1, 1, 1, 1};

    /**
     * @brief Linear RGB of edges hidden behind unselected surfaces.
     */
    Color hidden_edge_color_{0.1f, 0.04f, 0.02f, 1};

    /**
     * @brief Additive edge gain. Zero suppresses the edge while allowing a pattern.
     */
    float edge_strength_{3};

    /**
     * @brief Radius of the primary blur measured in reduced-resolution texels.
     */
    float edge_thickness_{1};

    /**
     * @brief Gain of a wider halo at half the edge-buffer resolution. Zero skips it.
     */
    float edge_glow_{};

    /**
     * @brief Physical-pixel divisor for edge detection and the primary blur.
     */
    unsigned downsample_ratio_{2};

    /**
     * @brief Reference pulse divisor. Zero keeps the two edge colors constant.
     */
    float pulse_period_{};

    /**
     * @brief Optional red-channel coverage pattern sampled six times across the View.
     */
    std::shared_ptr<const Texture> pattern_;

    /**
     * @brief Check whether this configuration can contribute any pixels.
     * @return True when a selection can draw an edge or an interior pattern.
     */
    [[nodiscard]] bool Enabled() const noexcept {
        return !selected_.empty() && (edge_strength_ > 0 || pattern_);
    }
};

}  // namespace XOS::Nerion
#endif
