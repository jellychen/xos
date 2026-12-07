/**
 * @file point-uniforms.h
 * @brief Common 128-byte point shader controls shared by all backends.
 */

#ifndef NXR_ADAPTER_POINT_UNIFORMS_H
#define NXR_ADAPTER_POINT_UNIFORMS_H

#include "clip-shift.h"

#include "draw.h"
#include "pass/draw-pass.h"
#include "scene-lighting.h"
#include "texture-uv.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Local transform, straight color, sprite extent and map coordinates.
 */
struct PointUniforms {
    /**
     * @brief Local-to-clip transform, before the corner offset.
     */
    Matrix transform_;

    /**
     * @brief Linear tint with already accumulated object opacity.
     */
    Color tint_;

    /**
     * @brief Reciprocal target width and height, attenuation scale, and physical diameter.
     */
    glm::vec4 raster_;

    /**
     * @brief UV matrix rows with cutoff and shader option bits in their last components.
     */
    TextureUv coordinates_;
};

static_assert(sizeof(PointUniforms) == 128);

/**
 * @brief Check whether a point shader needs to fetch the authored UV stream.
 * @param item Recorded draw containing the immutable vertex streams and active maps.
 * @return True when at least one active map uses a per-point UV.
 */
[[nodiscard]] inline bool HasPointMapCoordinates(const Draw& item) noexcept {
    return (item.material_.map_ || item.points_.alpha_map_) && !item.geometry_->PointUvs().empty();
}

/**
 * @brief Pack a point cloud's appearance and receiving viewport.
 * @param item Recorded point draw and its resolved material.
 * @param pass Receiving View's scale and logical height.
 * @param size Physical color target extent.
 * @param lighting View data indicating whether its projection is orthographic.
 * @return Native uniform bytes for the two shader stages.
 */
[[nodiscard]] inline PointUniforms MakePointUniforms(
    const Draw&          item,
    const DrawPass&      pass,
    PixelSize            size,
    const SceneLighting& lighting) noexcept {
    const auto& style = item.points_;
    const auto& tint  = item.material_.color_;
    auto        uv    = PackTextureUv(item.material_.map_, false);
    uv[0].w           = style.alpha_test_;
    const bool mapped = item.material_.map_ || style.alpha_map_;
    uv[1].w           = float(
        unsigned(style.vertex_colors_) | (unsigned(item.material_.Transparent()) << 1) |
        (unsigned(mapped) << 2) | (unsigned(HasPointMapCoordinates(item)) << 3) |
        (unsigned(!item.material_.fog_) << 4));
    // Orthographic cameras retain a fixed sprite size even when attenuation is requested.
    const float scale =
        style.attenuate_ && lighting.eye_direction_.w == 0 ? pass.logical_height_ * 0.5f : 0.0f;
    return {
        ShiftClip(item.transform_, pass.clip_shift_),
        {           tint.r_,             tint.g_, tint.b_, tint.a_ * item.material_.Opacity()},
        {1.0f / size.width_, 1.0f / size.height_,   scale,    pass.pixel_ratio_ * style.size_},
        uv
    };
}

}  // namespace XOS::Nerion::Detail
#endif
