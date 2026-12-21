/**
 * @file gtao.cc
 * @brief Record GTAO visibility, Poisson filtering and output composition.
 */

#include "gtao.h"
#include "occlusion-guide.h"
#include "occlusion-pass.h"
#include "scratch.h"
#include "../../adapter/frame.h"

#include <algorithm>
#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Record just the gather, filter and output stages needed for the selected mode.
 * @param frame Current submission and reusable scratch images.
 * @param source Color before applying GTAO.
 * @param target Destination for the next stack stage.
 * @param guide Geometry shared with the other occlusion effects.
 * @param options Validated horizon and Poisson settings.
 */
void AppendGtao(
    Frame&                frame,
    unsigned              source,
    unsigned              target,
    const OcclusionGuide& guide,
    const GtaoOptions&    options) {
    using Output        = GtaoOptions::Output;
    const bool external = bool(options.depth_texture_);
    if (external && options.depth_texture_->GetImage().size_ != guide.target_.size_) {
        throw std::invalid_argument("GTAO G-buffer dimensions must match the View raster");
    }
    const auto inputs = external ? source : AddOcclusionGuide(frame, guide);
    /*
     * External maps go directly through the device texture cache. Only the scalar
     * visibility image needs scratch storage between gather and denoise.
     */
    const auto record = [&](OcclusionPass pass) {
        pass.external_depth_   = options.depth_texture_;
        pass.external_normals_ = options.normal_texture_;
        frame.passes_.emplace_back(std::move(pass));
    };
    // The diagnostic guide is already in output format and needs no sampling kernel.
    if (options.output_ == Output::NORMAL) {
        const auto effect = external ? PostEffect::TextureOverlay(options.normal_texture_, 1)
                                     : PostEffect::Afterimage(0);
        frame.passes_.emplace_back(PostProcessPass{inputs, target, effect});
        return;
    }
    const auto& p     = guide.projection_;
    const auto& depth = guide.depth_;
    const auto  size  = guide.target_.size_;
    const float ortho = depth.orthographic_ ? 1.0f : 0.0f;
    // The SSAO depth diagnostic performs the same inverted linearization as GTAO.
    if (options.output_ == Output::DEPTH) {
        record(OcclusionPass{
            inputs,
            inputs,
            target,
            {p[0], p[1], p[2], p[3], depth.near_plane_, depth.far_plane_, ortho, 1}
        });
        return;
    }
    const bool composite = options.output_ == Output::COMPOSITE;
    const bool filter    = options.output_ != Output::OCCLUSION && options.denoise_radius_ > 0;
    // Retain fractional visibility when another pass will sample it. Diagnostic output can
    // otherwise go directly to the destination, avoiding a full-frame copy and allocation.
    const auto                         raw = composite || filter
                                                 ? AcquireScratch(frame, size, true, std::array{source, target, inputs})
                                                 : target;
    decltype(OcclusionPass::controls_) gather{
        p[0],
        p[1],
        p[2],
        p[3],
        depth.near_plane_,
        depth.far_plane_,
        ortho,
        5,
        options.radius_,
        options.distance_exponent_,
        options.thickness_,
        options.distance_falloff_,
        options.scale_,
        static_cast<float>(options.samples_),
        options.screen_space_radius_ ? 1.0f : 0.0f};
    if (options.clip_box_) {
        const auto& lo                        = options.clip_box_->minimum_;
        const auto& hi                        = options.clip_box_->maximum_;
        const auto& [qx, qy, qz, qw, x, y, z] = guide.pose_;
        const std::array clip{
            qx, qy, qz, qw, x, y, z, 1.0f, lo.x_, lo.y_, lo.z_, 0.0f, hi.x_, hi.y_, hi.z_, 0.0f};
        std::ranges::copy(clip, gather.begin() + 16);
    }
    record(OcclusionPass{inputs, inputs, raw, gather});
    auto visibility = raw;
    if (filter) {
        visibility =
            composite ? AcquireScratch(frame, size, true, std::array{source, target, inputs, raw})
                      : target;
        record(OcclusionPass{
            raw,
            inputs,
            visibility,
            {p[0],
              p[1],
              p[2],
              p[3],
              depth.near_plane_,
              depth.far_plane_,
              ortho, 6,
              1.0f / options.denoise_luma_phi_,
              1.0f / options.denoise_depth_phi_,
              options.denoise_normal_phi_,
              options.denoise_radius_,
              options.denoise_rings_,
              options.denoise_radius_exponent_,
              static_cast<float>(options.denoise_samples_)}
        });
    }
    // Multiply only the visible scene radiance, keeping premultiplied alpha unchanged.
    if (composite) {
        const PostEffect multiply{PostEffect::SAO_RESOLVE, {options.blend_intensity_}};
        frame.passes_.emplace_back(PostProcessPass{source, target, multiply, visibility});
    }
}

}  // namespace XOS::Nerion::Detail
