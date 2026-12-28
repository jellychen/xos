/**
 * @file wide-line-uniforms.h
 * @brief Packs camera, appearance and dash controls for instanced line shaders.
 */

#ifndef NXR_ADAPTER_WIDE_LINE_UNIFORMS_H
#define NXR_ADAPTER_WIDE_LINE_UNIFORMS_H

#include "clip-shift.h"

#include "draw.h"
#include "pass/draw-pass.h"
#include "scene-lighting.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Keep the native layout within Vulkan's guaranteed push constant size.
 */
struct WideLineUniforms {
    /**
     * @brief Local-to-output-clip transform.
     */
    Matrix transform_;

    /**
     * @brief Straight linear tint with inherited opacity.
     */
    Color tint_;

    /**
     * @brief Inverse physical extent, full line width, and raster flags.
     */
    glm::vec4 raster_;

    /**
     * @brief Dash scale, phase offset, length and following gap.
     */
    glm::vec4 dash_;

    /**
     * @brief Projection coefficients for world-unit expansion in eye space.
     */
    glm::vec4 projection_;
};

static_assert(sizeof(WideLineUniforms) == 128);

/**
 * @brief Select the number of vertices per instance from the packed shader controls.
 * @param controls Uniforms shared by the native draw and the vertex shader.
 * @return Four for a single quad or eight when intermediate cap rows carry attributes.
 */
[[nodiscard]] inline unsigned WideLineVertexCount(const WideLineUniforms& controls) noexcept {
    return (unsigned(controls.raster_.w) & 128u) != 0 ? 4u : 8u;
}

/**
 * @brief Detect when depth, tint and dash phase can be interpolated across a single quad.
 * @param draw Recorded line style and clip transform.
 * @return True when a two-triangle quad preserves the strip's fragment inputs.
 */
[[nodiscard]] inline bool WideLineCanUseQuad(const Draw& draw) noexcept {
    const auto& style = draw.WideLineSettings();
    // Each straight independent dash has one affine phase across the projected endpoints.
    if (!style.antialias_ || style.world_units_ || style.vertex_colors_ ||
        (style.dashed_ && draw.geometry_->WideLineHasJoins())) {
        return false;
    }
    const unsigned axes = draw.geometry_->WideLineVaryingAxes();
    for (int axis = 0; axis < 3; ++axis) {
        const auto& column = draw.transform_[axis];
        if ((axes & (1u << axis)) != 0 && (column.z != 0 || column.w != 0)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Check whether the shader can specialize an entire draw for independent solid quads.
 * @param draw Recorded line geometry and raster appearance.
 * @return True when the quad shader preserves all coverage and depth inputs of this stroke.
 */
[[nodiscard]] inline bool WideLineUsesIndependentQuad(const Draw& draw) noexcept {
    const auto& style = draw.WideLineSettings();
    if (style.dashed_ || draw.geometry_->WideLineHasJoins()) {
        return false;
    }
    // Compact strokes clip and project both endpoints, including varying Z and W.
    return (style.compact_ && style.antialias_ && !style.world_units_ && !style.vertex_colors_) ||
           WideLineCanUseQuad(draw);
}

/**
 * @brief Pack one line's raster parameters for a native scene pass.
 * @param draw Recorded appearance, geometry and model transform.
 * @param pass Scene View supplying its logical-to-physical pixel scale.
 * @param size Full target size in physical pixels.
 * @param lighting Camera data for the pass.
 * @param singleSample Whether rasterization uses one sample at the center of each pixel.
 * @return Native data shared by the vertex and fragment shaders.
 */
[[nodiscard]] inline WideLineUniforms MakeWideLineUniforms(
    const Draw&          draw,
    const DrawPass&      pass,
    PixelSize            size,
    const SceneLighting& lighting,
    bool                 singleSample) noexcept {
    const auto&    style = draw.WideLineSettings();
    const auto&    tint  = style.color_;
    // Analytic coverage needs blending even on an opaque stroke. Keep authored alpha policy separate.
    const bool     authoredAlpha = style.transparent_ || draw.Material().Opacity() < 1;
    const unsigned flags = unsigned(style.dashed_) | (unsigned(style.world_units_) << 1) |
                           (unsigned(style.vertex_colors_) << 2) |
                           (unsigned(authoredAlpha) << 3) |
                           (unsigned(lighting.eye_direction_.w != 0) << 4) |
                           (unsigned(style.antialias_) << 5) |
                           (unsigned(!draw.Material().fog_) << 6) |
                           (unsigned(WideLineCanUseQuad(draw)) << 7) |
                           (unsigned(!draw.geometry_->WideLineHasJoins()) << 8) |
                           (unsigned(singleSample) << 9) | (unsigned(style.compact_) << 10);
    const float width = style.world_units_ ? style.width_ : style.width_ * pass.pixel_ratio_;
    return {
        ShiftClip(draw.transform_, pass.clip_shift_),
        {           tint.r_,             tint.g_,          tint.b_, tint.a_ * draw.Material().Opacity()},
        {1.0f / size.width_, 1.0f / size.height_,            width,                       float(flags)},
        { style.dash_scale_,  style.dash_offset_, style.dash_size_,                    style.gap_size_},
        lighting.line_projection_
    };
}

}  // namespace XOS::Nerion::Detail
#endif
