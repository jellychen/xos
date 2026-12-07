/**
 * @file smaa.cc
 * @brief Reuse two scratch images to schedule SMAA at the View's physical extent.
 */

#include "smaa.h"
#include "scratch.h"
#include "../../adapter/frame.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Preserve color through edge detection and weight search, then filter the original.
 * @param frame Plan containing the source and destination slots.
 * @param source Complete color image.
 * @param target Distinct destination for the final neighborhood blend.
 */
void AppendSmaa(Frame& frame, unsigned source, unsigned target) {
    const auto size = frame.targets_[source].size_;
    // The mask contains only zeros and ones. Keep the reference's half-float precision for
    // interpolated area weights without also spending it on the edge image.
    const auto edges   = AcquireScratch(frame, size, false, std::array{source, target});
    const auto weights = AcquireScratch(frame, size, true, std::array{source, target, edges});
    frame.passes_.emplace_back(PostProcessPass{source, edges, PostEffect::SMAA_EDGES});
    frame.passes_.emplace_back(SmaaWeightsPass{edges, weights});
    frame.passes_.emplace_back(PostProcessPass{source, target, PostEffect::SMAA, weights});
}

}  // namespace XOS::Nerion::Detail
