/**
 * @file line-material.h
 * @brief Controls for instanced wide lines and their dash pattern.
 */

#ifndef NXR_RENDERABLE_LINE_MATERIAL_H
#define NXR_RENDERABLE_LINE_MATERIAL_H

#include "../core/color.h"
#include "../scene/material/clipping.h"
#include "../scene/material/blend-mode.h"
#include "../scene/material/custom-blend.h"
#include "../scene/material/depth-function.h"

#include <any>

namespace XOS::Nerion {

/**
 * @brief Set width, tint and an optional distance-based dash pattern on a Line2 object.
 */
struct LineMaterial {
    /**
     * @brief Linear color multiplier shared by every segment.
     */
    Color color_{1, 1, 1, 1};

    /**
     * @brief Uniform opacity in [0, 1]. Values below one enable blending.
     */
    float opacity_{1};

    /**
     * @brief Full width in logical pixels, or in world units when world_units_ is enabled.
     */
    float width_{1};

    /**
     * @brief Positive dash length in scaled local geometry units.
     */
    float dash_size_{1};

    /**
     * @brief Nonnegative gap length in the same units as dash_size_.
     */
    float gap_size_{1};

    /**
     * @brief Distance multiplier applied before looking up the dash pattern.
     */
    float dash_scale_{1};

    /**
     * @brief Signed phase added to the scaled distance along the path.
     */
    float dash_offset_{};

    /**
     * @brief Draw the repeating dash pattern with flat ends.
     */
    bool dashed_{};

    /**
     * @brief Interpret width_ in world units and apply camera projection to the stroke.
     */
    bool world_units_{};

    /**
     * @brief Multiply the tint by the interpolated colors of the segment endpoints.
     */
    bool vertex_colors_{};

    /**
     * @brief Blend authored RGBA even when uniform opacity is full.
     */
    bool transparent_{};

    /**
     * @brief Whether a surviving fragment stores depth independently of blending.
     */
    bool depth_write_{true};

    /**
     * @brief Estimate fractional edge coverage in the shader, including on single-sample Views.
     * @details The stroke blends in depth-sorted order and retains the explicit depth_write_
     * setting. Enable this for smooth edges without allocating a multisample target.
     */
    bool antialias_{};

    /**
     * @brief Apply the View's scene fog to the covered stroke color.
     */
    bool fog_{true};

    /**
     * @brief Test scene depth when drawing the stroke. False also prevents writing scene depth.
     */
    bool depth_test_{true};

    /**
     * @brief Select how premultiplied stroke fragments combine with scene color.
     */
    MaterialBlendMode blending_{MaterialBlendMode::NORMAL};

    /**
     * @brief Comparison used against the View's depth buffer.
     */
    DepthFunction depth_func_{DepthFunction::LESS_EQUAL};

    /**
     * @brief Allow the stroke to update the camera color target.
     * @details Disable while keeping depth_write_ to make the stroke a depth-only occluder.
     */
    bool color_write_{true};

    /**
     * @brief Enable depth adjustment for the filled triangles that form a wide stroke.
     */
    bool polygon_offset_{};

    /**
     * @brief Scale the maximum screen-space depth slope of those triangles.
     */
    float polygon_offset_factor_{};

    /**
     * @brief Constant depth-resolution offset. Negative values bring a stroke forward.
     */
    float polygon_offset_units_{};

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
     * @brief Prefer compact, antialiased screen quads for independent solid editor strokes.
     */
    bool compact_{};

    /**
     * @brief Optional application data. Starts empty and is ignored by the renderer.
     * @details Assign a copyable value and read it with std::any_cast<T>(&user_data_).
     */
    std::any user_data_{};

    /**
     * @brief Capture the renderable settings without retaining application data.
     * @return Independent frame settings with an empty user payload.
     */
    [[nodiscard]] LineMaterial CopyRenderState() const {
        return {
            .color_                 = color_,
            .opacity_               = opacity_,
            .width_                 = width_,
            .dash_size_             = dash_size_,
            .gap_size_              = gap_size_,
            .dash_scale_            = dash_scale_,
            .dash_offset_           = dash_offset_,
            .dashed_                = dashed_,
            .world_units_           = world_units_,
            .vertex_colors_         = vertex_colors_,
            .transparent_           = transparent_,
            .depth_write_           = depth_write_,
            .antialias_             = antialias_,
            .fog_                   = fog_,
            .depth_test_            = depth_test_,
            .blending_              = blending_,
            .depth_func_            = depth_func_,
            .color_write_           = color_write_,
            .polygon_offset_        = polygon_offset_,
            .polygon_offset_factor_ = polygon_offset_factor_,
            .polygon_offset_units_  = polygon_offset_units_,
            .custom_blend_          = custom_blend_,
            .clipping_              = clipping_,
            .alpha_to_coverage_     = alpha_to_coverage_,
            .compact_               = compact_,
        };
    }
};

}  // namespace XOS::Nerion
#endif
