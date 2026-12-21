/**
 * @file bloom.h
 * @brief Plans the separable convolution and additive resolve used by Bloom.
 */

#ifndef NXR_RENDER_POSTPROCESS_BLOOM_H
#define NXR_RENDER_POSTPROCESS_BLOOM_H

#include "../post-effect.h"

#include <array>

namespace XOS::Nerion::Detail {

struct Frame;

/**
 * @brief Schedules both blur passes, retaining the original until the final additive resolve.
 * @param scratch Distinct, size-matched target indices borrowed from this effect stack.
 */
void AppendBloom(
    Frame&                         frame,
    unsigned                       source,
    unsigned                       target,
    const PostEffect&              effect,
    const std::array<unsigned, 2>& scratch);

}  // namespace XOS::Nerion::Detail

#endif
