/**
 * @file point-uniforms.h
 * @brief Common 128-byte point shader controls shared by all backends.
 */

#ifndef NXR_ADAPTER_POINT_UNIFORMS_H
#define NXR_ADAPTER_POINT_UNIFORMS_H

#include "clip-shift.h"

#include "draw.h"
#include "pass/draw-pass.h"
#include "point-raster-limits.h"
#include "scene-lighting.h"
#include "texture-uv.h"

#include <algorithm>
#include <cmath>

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
    return (item.Material().map_ || item.PointSettings().alpha_map_) && !item.geometry_->PointUvs().empty();
}

/**
 * @brief Choose the native point diameter when the receiving pass can preserve sprite coverage.
 * @param item Recorded point cloud with its original vertex stream.
 * @param pass Active logical-to-physical scale and sample offset.
 * @param size Physical color raster extent used by the pass.
 * @param multisampled Whether the hardware will cover multiple samples per pixel.
 * @param orthographic Whether the camera leaves size attenuation disabled.
 * @param limits Device limits for aliased point primitives.
 * @return Physical diameter for native point draws, or zero to expand quads.
 */
[[nodiscard]] inline float NativePointDiameter(
    const Draw&           item,
    const DrawPass&       pass,
    PixelSize             size,
    bool                  multisampled,
    bool                  orthographic,
    PointRasterLimits     limits) noexcept {
    const auto& style = item.PointSettings();
    if (style.force_quads_) {
        return 0;
    }
    const float diameter = pass.pixel_ratio_ * style.size_;
    const bool  variable = style.attenuate_ && !orthographic;
    float       extent   = diameter;
    if (variable) {
        /*
         * Only devices with fractional point sizes can follow the perspective
         * scale. Keep sprites requiring UV interpolation on the quad path.
         */
        if (item.Material().map_ || style.alpha_map_ || limits.maximum_ <= 1 ||
            limits.minimum_ > 1 || limits.granularity_ > 0.125f) {
            return 0;
        }
    } else if (diameter <= 1) {
        // A mapped unit sprite retains the original quad's subpixel sampling convention.
        const bool spriteMap =
            (item.Material().map_ || style.alpha_map_) && !HasPointMapCoordinates(item);
        return spriteMap ? 0 : 1;
    }
    /*
     * Fixed diameters must be representable integers. Keep multisampling and
     * deformed geometry on quads for both fixed and attenuated diameters.
     */
    if (multisampled || !item.Morph().empty() ||
        (!variable && (diameter < limits.minimum_ || diameter > limits.maximum_ ||
                       std::floor(diameter) != diameter))) {
        return 0;
    }
    if (!variable && limits.granularity_ > 0) {
        const float steps = (diameter - limits.minimum_) / limits.granularity_;
        if (std::abs(steps - std::round(steps)) > 1e-4f) {
            return 0;
        }
    }
    // Clip planes in native point rasterization can discard the center before expanding it.
    // Keep the conservative extent of each sprite inside the framebuffer including raster rounding.
    const auto& box = item.geometry_->LocalBounds();
    if (!box || size.width_ <= 0 || size.height_ <= 0) {
        return 0;
    }
    const auto projected = ShiftClip(item.transform_, pass.clip_shift_);
    if (variable) {
        /*
         * W is affine. Its minimum over the box bounds the largest sprite,
         * including particles whose centers lie just outside the viewport.
         */
        const auto& lo      = box->minimum_;
        const auto& hi      = box->maximum_;
        const float nearest = projected[3].w +
                              std::min(projected[0].w * lo.x_, projected[0].w * hi.x_) +
                              std::min(projected[1].w * lo.y_, projected[1].w * hi.y_) +
                              std::min(projected[2].w * lo.z_, projected[2].w * hi.z_);
        if (!(nearest > 0)) {
            return 0;
        }
        extent = std::max(1.0f, diameter * pass.logical_height_ * 0.5f / nearest);
        if (extent > limits.maximum_) {
            return 0;
        }
    }
    const float innerX = 1.0f - (extent + 2.0f) / size.width_;
    const float innerY = 1.0f - (extent + 2.0f) / size.height_;
    // An affine clip half-space contains the whole AABB when it contains all its corners.
    for (unsigned corner = 0; corner < 8; ++corner) {
        const auto clip = projected * glm::vec4{
            (corner & 1u) ? box->maximum_.x_ : box->minimum_.x_,
            (corner & 2u) ? box->maximum_.y_ : box->minimum_.y_,
            (corner & 4u) ? box->maximum_.z_ : box->minimum_.z_,
            1.0f};
        if (!(clip.w > 0 && std::abs(clip.x) < innerX * clip.w &&
              std::abs(clip.y) < innerY * clip.w && clip.z >= 0 && clip.z <= clip.w)) {
            return 0;
        }
    }
    return diameter;
}

/**
 * @brief Pack a point cloud's appearance and receiving viewport.
 * @param item Recorded point draw and its resolved material.
 * @param pass Receiving View's scale and logical height.
 * @param size Physical color target extent.
 * @param lighting View data indicating whether its projection is orthographic.
 * @param hardwareDiameter Native diameter in pixels, or zero for an expanded sprite.
 * @return Native uniform bytes for the two shader stages.
 */
[[nodiscard]] inline PointUniforms MakePointUniforms(
    const Draw&          item,
    const DrawPass&      pass,
    PixelSize            size,
    const SceneLighting& lighting,
    float                hardwareDiameter) noexcept {
    const auto& style         = item.PointSettings();
    const auto& tint          = item.MaterialColor();
    auto        uv            = PackTextureUv(item.Material().map_, false);
    uv[0].w                   = style.alpha_test_;
    const bool mapped         = item.Material().map_ || style.alpha_map_;
    const bool authoredUv     = HasPointMapCoordinates(item);
    const bool nativeSpriteUv = hardwareDiameter > 1 && mapped && !authoredUv;
    // A native unit point covers one sample. Radial fading would randomly erase it
    // as the projected center crosses pixel corners during camera motion.
    const bool disk = style.surface_marker_ && hardwareDiameter != 1;
    uv[1].w         = float(
        unsigned(style.vertex_colors_) | (unsigned(item.Material().Transparent()) << 1) |
        (unsigned(mapped) << 2) | (unsigned(authoredUv) << 3) |
        (unsigned(!item.Material().fog_) << 4) | (unsigned(nativeSpriteUv) << 5) |
        (unsigned(disk) << 6) | (unsigned(item.reversed_depth_) << 7));
    // Orthographic cameras retain a fixed sprite size even when attenuation is requested.
    const float scale =
        style.attenuate_ && lighting.eye_direction_.w == 0 ? pass.logical_height_ * 0.5f : 0.0f;
    const float diameter =
        hardwareDiameter > 0 ? hardwareDiameter : pass.pixel_ratio_ * style.size_;
    return {
        ShiftClip(item.transform_, pass.clip_shift_),
        {           tint.r_,             tint.g_, tint.b_, tint.a_ * item.Material().Opacity()},
        {1.0f / size.width_, 1.0f / size.height_,   scale,    diameter},
        uv
    };
}

}  // namespace XOS::Nerion::Detail
#endif
