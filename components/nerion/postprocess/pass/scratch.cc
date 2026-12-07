/**
 * @file scratch.cc
 * @brief Reuse transient FBOs and textures by recording into compatible frame slots.
 */

#include "scratch.h"
#include "../../adapter/frame.h"

#include <algorithm>

namespace XOS::Nerion::Detail {

/**
 * @brief Reserve a free slot of this extent and format, growing the pool only if necessary.
 * @param frame Frame that owns the target table.
 * @param size Physical texture extent.
 * @param hdr Whether the pass needs a floating-point color target.
 * @param occupied Inputs and outputs still live in the current operation.
 * @return Index of the reusable or newly declared intermediate.
 */
unsigned AcquireScratch(Frame& frame, PixelSize size, bool hdr, std::span<const unsigned> occupied) {
    for (const auto slot : frame.post_process_scratch_) {
        const auto& target = frame.targets_[slot];
        if (target.size_ == size && target.hdr_ == hdr &&
            std::ranges::find(frame.occupied_scratch_, slot) == frame.occupied_scratch_.end() &&
            std::ranges::find(occupied, slot) == occupied.end()) {
            return slot;
        }
    }
    const auto slot = static_cast<unsigned>(frame.targets_.size());
    frame.targets_.push_back({.size_ = size, .image_ = {}, .hdr_ = hdr});
    frame.post_process_scratch_.push_back(slot);
    return slot;
}

}  // namespace XOS::Nerion::Detail
