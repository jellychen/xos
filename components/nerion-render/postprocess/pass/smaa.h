/**
 * @file smaa.h
 * @brief Plan the three passes of the SMAA 1x preset.
 */

#ifndef NXR_RENDER_POSTPROCESS_SMAA_H
#define NXR_RENDER_POSTPROCESS_SMAA_H

namespace XOS::Nerion::Detail {

struct Frame;

/**
 * @brief Detect edges, compute their blend weights, and resolve back to color.
 * @param frame Recorded frame with the shared scratch pool.
 * @param source Unfiltered image at the current stack position.
 * @param target Replacement color attachment sampled by the next stage.
 */
void AppendSmaa(Frame& frame, unsigned source, unsigned target);

}  // namespace XOS::Nerion::Detail
#endif
