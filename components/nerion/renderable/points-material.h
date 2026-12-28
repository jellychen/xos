/**
 * @file points-material.h
 * @brief Unlit point sprite size, color, texture and coverage controls.
 */

#ifndef NXR_RENDERABLE_POINTS_MATERIAL_H
#define NXR_RENDERABLE_POINTS_MATERIAL_H

#include "../core/color.h"
#include "../scene/material/clipping.h"
#include "../scene/material/blend-mode.h"
#include "../scene/material/custom-blend.h"
#include "../scene/material/depth-function.h"

#include <any>
#include <memory>

namespace XOS::Nerion {

class Texture;

/**
 * @brief Set the tint, display size and optional maps of a Points object.
 * @details Maps use the geometry UV when supplied and the sprite's square coordinates otherwise.
 * The color map's UV transform applies to both samplers. The alpha map multiplies coverage
 * using its green channel.
 */
struct PointsMaterial {
    /**
     * @brief Linear tint multiplied into each sprite.
     */
    Color color_{1, 1, 1, 1};

    /**
     * @brief Optional mapped color and alpha.
     */
    std::shared_ptr<const Texture> map_;

    /**
     * @brief Uniform opacity in [0, 1]. Values below one enable blending.
     */
    float opacity_{1};

    /**
     * @brief Blend authored RGBA even when uniform opacity is one.
     */
    bool transparent_{};

    /**
     * @brief Diameter in logical pixels before perspective attenuation. Zero hides the cloud.
     */
    float size_{1};

    /**
     * @brief Scale the sprite by half the logical View height divided by eye depth in perspective.
     */
    bool size_attenuation_{true};

    /**
     * @brief Multiply by each point's authored linear RGBA channels.
     */
    bool vertex_colors_{};

    /**
     * @brief Discard pixels whose combined alpha is below this threshold in [0, 1].
     */
    float alpha_test_{};

    /**
     * @brief Optional coverage texture sampled from its green channel.
     */
    std::shared_ptr<const Texture> alpha_map_;

    /**
     * @brief Whether to update scene depth after the point fragment passes the depth test.
     */
    bool depth_write_{true};

    /**
     * @brief Test scene depth when drawing points. False also prevents writing scene depth.
     */
    bool depth_test_{true};

    /**
     * @brief Apply the View's scene fog to the covered point color.
     */
    bool fog_{true};

    /**
     * @brief Select how premultiplied sprite fragments combine with scene color.
     */
    MaterialBlendMode blending_{MaterialBlendMode::NORMAL};

    /**
     * @brief Comparison used against the View's depth buffer.
     */
    DepthFunction depth_func_{DepthFunction::LESS_EQUAL};

    /**
     * @brief Allow covered points to update the camera color target.
     * @details Disable while keeping depth_write_ to retain just the point coverage in depth.
     */
    bool color_write_{true};

    /**
     * @brief Blend state used when blending_ is MaterialBlendMode::CUSTOM.
     */
    MaterialCustomBlend custom_blend_{};
    /**
     * @brief Optional world-space clipping for this material.
     */
    MaterialClipping clipping_{};

    /**
     * @brief Smooth alpha tests and clipping through the View's multisample coverage.
     * @details Enable MSAA on the Scene or SceneView for fractional sample coverage.
     */
    bool alpha_to_coverage_{};

    /**
     * @brief Request four-vertex sprite quads for every point, including fixed-size points.
     * @details Leave false to select the native point topology where it preserves coverage.
     */
    bool force_quads_{};

    /**
     * @brief Draw a round surface marker with procedural coverage and prefer center depth testing.
     * @details Backends without a readable scene depth use fixed-function depth testing.
     */
    bool surface_marker_{};

    /**
     * @brief Optional application data. Starts empty and is ignored by the renderer.
     * @details Assign a copyable value and read it with std::any_cast<T>(&user_data_).
     */
    std::any user_data_{};
};

}  // namespace XOS::Nerion
#endif
