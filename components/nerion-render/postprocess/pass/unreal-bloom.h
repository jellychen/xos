/**
 * @file unreal-bloom.h
 * @brief Records a highlight filter, blur pyramid, mip resolve, and additive composite.
 */

#ifndef NXR_RENDER_POSTPROCESS_UNREAL_BLOOM_H
#define NXR_RENDER_POSTPROCESS_UNREAL_BLOOM_H

#include "../post-effect.h"

namespace XOS::Nerion::Detail {

struct Frame;

/**
 * @brief Append the reference's five Gaussian scales using the shared intermediate pool.
 * @param frame Recorded frame and its intermediate images.
 * @param source Original color image with completed effects before this stage.
 * @param target Replacement color image for downstream effects or output.
 * @param effect Validated intensity, radius, luminance threshold, and optional linear tints.
 */
void AppendUnrealBloom(Frame& frame, unsigned source, unsigned target, const PostEffect& effect);

}  // namespace XOS::Nerion::Detail
#endif
