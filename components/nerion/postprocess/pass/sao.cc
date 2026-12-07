/**
 * @file sao.cc
 * @brief Plan scalable ambient obscurance and its two-axis edge-preserving filter.
 */

#include "sao.h"
#include "occlusion-guide.h"
#include "occlusion-pass.h"
#include "scratch.h"
#include "../../adapter/frame.h"

#include <cmath>
#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Validate domains used by the normalized distance, Gaussian and shader loop.
 * @param options Requested spiral and filter controls.
 */
void ValidateSao(const SaoOptions& options) {
    const auto nonnegative = [](float value) { return value >= 0 && std::isfinite(value); };
    if (!nonnegative(options.bias_) || !nonnegative(options.intensity_) ||
        !(options.scale_ > 0 && std::isfinite(options.scale_)) ||
        !nonnegative(options.kernel_radius_) || !nonnegative(options.min_resolution_) ||
        options.blur_radius_ > 64 || !nonnegative(options.blur_depth_cutoff_) ||
        !(options.blur_standard_deviation_ > 0 &&
          std::isfinite(options.blur_standard_deviation_)) ||
        options.output_ > SaoOptions::Output::NORMAL) {
        throw std::invalid_argument("Invalid SAO spiral, blur or output controls");
    }
}

/**
 * @brief Gather normalized obscurance, filter it without crossing depth edges, and resolve.
 * @param frame Current submission and its reusable full-resolution scratch images.
 * @param source View color before SAO.
 * @param target Distinct destination for this stack stage.
 * @param guide Matching mesh normals and sampleable depth.
 * @param options Validated parameters and selected output.
 */
void AppendSao(
    Frame&                frame,
    unsigned              source,
    unsigned              target,
    const OcclusionGuide& guide,
    const SaoOptions&     options) {
    const auto inputs = AddOcclusionGuide(frame, guide);
    using Output      = SaoOptions::Output;
    if (options.output_ == Output::NORMAL) {
        frame.passes_.emplace_back(PostProcessPass{inputs, target, PostEffect::Afterimage(0)});
        return;
    }
    const auto size      = guide.target_.size_;
    const bool blur      = options.blur_ && options.blur_radius_ != 0;
    const bool composite = options.output_ == Output::COMPOSITE;
    // Write visibility diagnostics directly when the next stage will not sample the result.
    // Keep intermediate visibility in half float and leave the original scene color live.
    const auto obscurance =
        composite || blur ? AcquireScratch(frame, size, true, std::array{source, target, inputs})
                          : target;
    const auto& p     = guide.projection_;
    const auto& depth = guide.depth_;
    const float ortho = depth.orthographic_ ? 1.0f : 0.0f;
    frame.passes_.emplace_back(OcclusionPass{
        inputs,
        inputs,
        obscurance,
        {p[0],
          p[1],
          p[2],
          p[3],
          depth.near_plane_,
          depth.far_plane_,
          ortho, 2,
          options.kernel_radius_,
          options.bias_,
          options.scale_ / depth.far_plane_,
          options.intensity_,
          options.min_resolution_ * depth.far_plane_}
    });
    if (blur) {
        const auto intermediate =
            AcquireScratch(frame, size, true, std::array{source, target, inputs, obscurance});
        const auto sigma = static_cast<double>(options.blur_standard_deviation_);
        // The normalization constant cancels in the weighted sum. The shader generates
        // subsequent Gaussian weights by multiplying this decay and its powers.
        const float decay  = static_cast<float>(std::exp(-0.5 / (sigma * sigma)));
        const float cutoff = options.blur_depth_cutoff_ * (depth.far_plane_ - depth.near_plane_);
        const float radius = static_cast<float>(options.blur_radius_);
        const decltype(OcclusionPass::controls_) vertical{
            0, 0, 0, 0, depth.near_plane_, depth.far_plane_, ortho, 3, radius, decay, cutoff};
        auto horizontal = vertical;
        horizontal[7]   = 4;
        frame.passes_.emplace_back(OcclusionPass{obscurance, inputs, intermediate, vertical});
        // Reuse the gather attachment when the composite still needs to sample visibility.
        frame.passes_.emplace_back(
            OcclusionPass{intermediate, inputs, composite ? obscurance : target, horizontal});
    }
    if (composite) {
        frame.passes_.emplace_back(
            PostProcessPass{source, target, PostEffect{PostEffect::SAO_RESOLVE, {1}}, obscurance});
    }
}

}  // namespace XOS::Nerion::Detail
