/**
 * @file ssr.cc
 * @brief Schedule a screen-space ray pass, optional cross filtering and composition.
 */

#include "ssr.h"
#include "occlusion-guide.h"
#include "occlusion-pass.h"
#include "scratch.h"
#include "../../adapter/frame.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Validate the finite reflection parameters before the trace uses them.
 * @param options Opacity, raster scale, ray distances and output mode.
 * @throws std::invalid_argument For negative distances or controls outside their domains.
 */
void ValidateSsr(const SsrOptions& options) {
    if (!(options.opacity_ >= 0 && options.opacity_ <= 1) ||
        !(options.max_distance_ > 0 && std::isfinite(options.max_distance_)) ||
        !(options.thickness_ >= 0 && std::isfinite(options.thickness_)) ||
        !(options.resolution_scale_ > 0 && options.resolution_scale_ <= 1) ||
        options.output_ > SsrOptions::Output::BEAUTY) {
        throw std::invalid_argument("Invalid SSR opacity, ray distances, scale or output");
    }
}

/**
 * @brief Borrow the retained mask if it was painted with these mesh identities.
 * @param guide Shared geometry and receiver images for the current View.
 * @param options Current requested selection.
 * @return Matching mask or null if this guide has not painted that selection.
 */
const SsrSelection* FindSsrSelection(const OcclusionGuide& guide, const SsrOptions& options) {
    const auto match = std::ranges::find_if(
        guide.selections_, [&](const SsrSelection& mask) { return mask.Matches(options); });
    return match == guide.selections_.end() ? nullptr : &*match;
}

/**
 * @brief Run only the SSR stages required by the configured output.
 * @param frame Submission storing frame-scoped and retained resources.
 * @param source Image arriving from the preceding stack element.
 * @param target Result image at full View resolution.
 * @param radiance Color sampled by the ray, including previous reflection bounces when enabled.
 * @param guide Shared mesh inputs used for precise ray/geometry alignment.
 * @param options Validated effect settings.
 * @param selection Optional receiver image painted with this guide.
 * @param nextHistory Optional composite destination when the visible output is a diagnostic.
 */
void AppendSsr(
    Frame&                  frame,
    unsigned                source,
    unsigned                target,
    unsigned                radiance,
    const OcclusionGuide&   guide,
    const SsrOptions&       options,
    const SsrSelection*     selection,
    std::optional<unsigned> nextHistory) {
    using Output = SsrOptions::Output;
    std::optional<unsigned> mask;
    if (selection) {
        // A mask just painted in this submission already has an attachment index and layout.
        const auto found =
            std::ranges::find(frame.targets_, selection->target_.image_, &FrameTarget::image_);
        mask = static_cast<unsigned>(found - frame.targets_.begin());
        if (found == frame.targets_.end()) {
            frame.targets_.push_back(selection->target_);
        }
    }
    if (options.output_ == Output::SELECTION) {
        frame.passes_.emplace_back(PostProcessPass{*mask, target, PostEffect::Afterimage(0)});
        return;
    }
    const auto inputs = AddOcclusionGuide(frame, guide);
    const auto sampledDepth =
        guide.ssr_depth_ ? AddOcclusionTarget(frame, *guide.ssr_depth_) : inputs;
    const auto normals =
        guide.ssr_normals_ ? AddOcclusionTarget(frame, *guide.ssr_normals_) : inputs;
    const auto& p     = guide.projection_;
    const auto& depth = guide.depth_;
    const float ortho = depth.orthographic_ ? 1.0f : 0.0f;
    if (options.output_ == Output::DEPTH || options.output_ == Output::NORMAL) {
        // Share the inverted depth diagnostic; normals need transparent black beyond the mesh.
        const float stage = options.output_ == Output::DEPTH ? 1.0f : 8.0f;
        frame.passes_.emplace_back(OcclusionPass{
            inputs,
            sampledDepth,
            target,
            {p[0], p[1], p[2], p[3], depth.near_plane_, depth.far_plane_, ortho, stage},
            std::nullopt,
            normals
        });
        return;
    }
    const auto      size  = guide.target_.size_;
    const auto      scale = static_cast<double>(options.resolution_scale_);
    const PixelSize raySize{
        std::max(1, static_cast<int>(std::lround(size.width_ * scale))),
        std::max(1, static_cast<int>(std::lround(size.height_ * scale)))};

    // Keep the reference's normalized storage for byte output and preserve HDR radiance through
    // both filters when the input View will be tone mapped later.
    const bool hdr = frame.targets_[source].hdr_;
    const auto reflection =
        AcquireScratch(frame, raySize, hdr, std::array{source, target, radiance, inputs});
    frame.passes_.emplace_back(OcclusionPass{
        radiance,
        sampledDepth,
        reflection,
        {p[0],
          p[1],
          p[2],
          p[3],
          depth.near_plane_,
          depth.far_plane_,
          ortho, 7,
          options.opacity_,
          options.max_distance_,
          options.thickness_,
          options.infinite_thickness_ ? 1.0f : 0.0f,
          static_cast<float>(raySize.width_),
          static_cast<float>(raySize.height_),
          options.distance_attenuation_ ? 1.0f : 0.0f,
          options.fresnel_ ? 1.0f : 0.0f,
          mask ? 1.0f : 0.0f},
        mask,
        normals
    });
    if (options.blur_) {
        // The second cross filter can reuse the trace image after the first has consumed it.
        const auto intermediate = AcquireScratch(
            frame, raySize, hdr, std::array{source, target, inputs, radiance, reflection});
        const PostEffect filter{PostEffect::SSR_FILTER};
        frame.passes_.emplace_back(PostProcessPass{reflection, intermediate, filter});
        frame.passes_.emplace_back(PostProcessPass{intermediate, reflection, filter});
    }
    const bool       reflectOnly = options.output_ == Output::REFLECTION;
    const PostEffect resolve{PostEffect::SSR_RESOLVE, {reflectOnly ? 1.0f : 0.0f}};
    if (nextHistory && *nextHistory != target) {
        // Only the published diagnostic is isolated. The next bounce still needs a full composite.
        frame.passes_.emplace_back(
            PostProcessPass{source, *nextHistory, PostEffect{PostEffect::SSR_RESOLVE}, reflection});
    }
    frame.passes_.emplace_back(PostProcessPass{source, target, resolve, reflection});
}

}  // namespace XOS::Nerion::Detail
