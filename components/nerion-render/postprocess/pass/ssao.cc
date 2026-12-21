/**
 * @file ssao.cc
 * @brief Plan the centered geometry guide and the ordered SSAO gather and resolve passes.
 */

#include "ssao.h"
#include "scratch.h"
#include "occlusion-pass.h"
#include "../../adapter/frame.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Select diagnostic output or schedule a compact sample-count buffer and its resolve.
 * @param frame Submission into which the effect is inserted.
 * @param source Working color at the current stack position.
 * @param target Destination for the composed or diagnostic color.
 * @param guide Mesh normals, native depth, and their projection.
 * @param options Options validated when the effect was constructed.
 */
void AppendSsao(
    Frame&                frame,
    unsigned              source,
    unsigned              target,
    const OcclusionGuide& guide,
    const SsaoOptions&    options) {
    const auto inputs = AddOcclusionGuide(frame, guide);
    using Output      = SsaoOptions::Output;
    if (options.output_ == Output::NORMAL) {
        frame.passes_.emplace_back(PostProcessPass{inputs, target, PostEffect::Afterimage(0)});
        return;
    }
    const bool visualizeDepth = options.output_ == Output::DEPTH;
    // Each gather counts at most 64 hits. An 8-bit byte stores every count exactly, allowing
    // the box filter to average integer sample counts without an intermediate HDR attachment.
    const auto raw =
        visualizeDepth
            ? target
            : AcquireScratch(frame, guide.target_.size_, false, std::array{source, target, inputs});
    const auto& p = guide.projection_;
    frame.passes_.emplace_back(OcclusionPass{
        inputs,
        inputs,
        raw,
        {p[0],
          p[1],
          p[2],
          p[3],
          guide.depth_.near_plane_,
          guide.depth_.far_plane_,
          guide.depth_.orthographic_ ? 1.0f : 0.0f,
          visualizeDepth ? 1.0f : 0.0f,
          options.kernel_radius_,
          options.min_distance_,
          options.max_distance_,
          static_cast<float>(options.kernel_size_)}
    });
    if (!visualizeDepth) {
        const PostEffect resolve{
            PostEffect::SSAO_RESOLVE,
            {255.0f / options.kernel_size_, static_cast<float>(options.output_)}
        };
        frame.passes_.emplace_back(PostProcessPass{source, target, resolve, raw});
    }
}

}  // namespace XOS::Nerion::Detail
