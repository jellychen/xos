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
#include <cmath>
#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Validate the sampling controls before they become GPU loop bounds and divisors.
 * @param options User-supplied range, sensitivity and sample counts.
 * @throws std::invalid_argument If a parameter is outside its supported range.
 */
void ValidateGtao(const GtaoOptions& options) {
    // Denominators and exponents must stay finite. Only the optional filter accepts a zero radius.
    const auto nonnegative = [](float value) { return value >= 0 && std::isfinite(value); };
    const auto positive    = [&](float value) { return value > 0 && nonnegative(value); };
    if (!positive(options.radius_) || !positive(options.distance_exponent_) ||
        !positive(options.thickness_) || !positive(options.scale_) ||
        !(options.distance_falloff_ >= 0 && options.distance_falloff_ <= 1) ||
        !(options.blend_intensity_ >= 0 && options.blend_intensity_ <= 1) ||
        !positive(options.denoise_luma_phi_) || !positive(options.denoise_depth_phi_) ||
        !nonnegative(options.denoise_normal_phi_) || !nonnegative(options.denoise_radius_) ||
        !nonnegative(options.denoise_rings_) || !positive(options.denoise_radius_exponent_) ||
        options.samples_ == 0 || options.samples_ > 64 || options.denoise_samples_ == 0 ||
        options.denoise_samples_ > 64 || options.output_ > GtaoOptions::Output::OFF) {
        throw std::invalid_argument("Invalid GTAO horizon, Poisson filter or output controls");
    }
    const auto& depth  = options.depth_texture_;
    const auto& normal = options.normal_texture_;
    /*
     * Mixing projected surfaces or applying a transfer curve corrupts reconstructed positions.
     */
    if (bool(depth) != bool(normal) ||
        (depth && (depth->GetImage().size_ != normal->GetImage().size_ ||
                   depth->ColorSpace() != TextureColorSpace::LINEAR ||
                   normal->ColorSpace() != TextureColorSpace::LINEAR))) {
        throw std::invalid_argument("GTAO requires matching linear depth and normal textures");
    }
    if (options.clip_box_) {
        const auto&      lo = options.clip_box_->minimum_;
        const auto&      hi = options.clip_box_->maximum_;
        const std::array bounds{lo.x_, lo.y_, lo.z_, hi.x_, hi.y_, hi.z_};
        if (lo.x_ > hi.x_ || lo.y_ > hi.y_ || lo.z_ > hi.z_ ||
            !std::ranges::all_of(bounds, [](float value) { return std::isfinite(value); })) {
            throw std::invalid_argument("GTAO clip box needs finite ordered world-space bounds");
        }
    }
}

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
    using Output      = GtaoOptions::Output;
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
