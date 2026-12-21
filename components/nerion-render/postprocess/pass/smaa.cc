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
    /*
     * The blend reads only the weights and original color. Its transient LDR
     * destination can hold the edge mask until the weight search finishes.
     * The pool excludes retained images and presentation attachments.
     */
    const auto edges   = AcquireScratch(frame, size, false, std::array{source});
    const auto weights = AcquireScratch(frame, size, true, std::array{source, target, edges});
    frame.passes_.emplace_back(PostProcessPass{source, edges, PostEffect::SMAA_EDGES});
    frame.passes_.emplace_back(SmaaWeightsPass{edges, weights});
    frame.passes_.emplace_back(PostProcessPass{source, target, PostEffect::SMAA, weights});
}

}  // namespace XOS::Nerion::Detail
