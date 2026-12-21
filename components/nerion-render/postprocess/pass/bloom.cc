/**
 * @file bloom.cc
 * @brief Records the Bloom graph against existing frame attachments.
 */

#include "bloom.h"
#include "../../adapter/frame.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Schedules both blur passes, retaining the original until the final additive resolve.
 * @param frame Frame data for the current submission.
 * @param source Source image for the current pass.
 * @param target Destination selected for this pass.
 * @param effect Effect configuration for the current pass.
 * @param scratch Distinct, size-matched target indices borrowed from this effect stack.
 */
void AppendBloom(
    Frame&                         frame,
    unsigned                       source,
    unsigned                       target,
    const PostEffect&              effect,
    const std::array<unsigned, 2>& scratch) {
    // Three.js specifies one normalized step per 512 texels regardless of the render extent.
    // Keep that distance for both axes so framebuffer scaling does not change the halo radius.
    constexpr float  step  = 1.0f / 512;
    const float      sigma = effect.parameters_[1];
    const PostEffect horizontal{
        PostEffect::BLOOM_CONVOLUTION, {step, 0, sigma}
    };
    const PostEffect vertical{
        PostEffect::BLOOM_CONVOLUTION, {0, step, sigma}
    };
    frame.passes_.emplace_back(PostProcessPass{source, scratch[0], horizontal});
    frame.passes_.emplace_back(PostProcessPass{scratch[0], scratch[1], vertical});
    frame.passes_.emplace_back(PostProcessPass{source, target, effect, scratch[1]});
}

}  // namespace XOS::Nerion::Detail
