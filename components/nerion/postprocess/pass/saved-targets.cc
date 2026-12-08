/**
 * @file saved-targets.cc
 * @brief Records native copies for Save and provides transactional publication of saved pixels.
 */

#include "saved-targets.h"
#include "../post-capture.h"
#include "../../adapter/frame.h"

#include <algorithm>

namespace XOS::Nerion::Detail {

/**
 * @brief Reclaim dead captures and mark whether new copies may be published.
 * @param preview Whether to keep all previously published images unchanged.
 */
void SavedTargets::Begin(bool preview) {
    std::erase_if(images_, [](const auto& entry) { return entry.first.expired(); });
    preview_ = preview;
}

/**
 * @brief Schedule a same-size transfer without replacing the current stack image.
 * @param frame Submission that owns the source and destination attachments.
 * @param source Index of the input at the Save position.
 * @param capture Shared logical identity of the destination.
 * @param srgb Whether this stage contains encoded sRGB color.
 */
void SavedTargets::Append(Frame& frame, unsigned source, const PostCapture& capture, bool srgb) {
    const auto& current    = frame.targets_[source];
    const auto  staged     = Stage(frame, current.size_, current.hdr_, capture, srgb);
    frame.passes_.emplace_back(CopyColorPass{source, staged});
}

/**
 * @brief Reuse a spare attachment without writing over the currently published image.
 * @param frame Submission planning the attachment and its writes.
 * @param size Extent in physical pixels.
 * @param hdr Whether the stage stores half-float color.
 * @param capture Shared identity to publish after submission.
 * @param srgb Whether the staged image contains display-encoded color.
 * @return Attachment index available to the producer of this image.
 */
unsigned SavedTargets::Stage(
    Frame& frame, PixelSize size, bool hdr, const PostCapture& capture, bool srgb) {
    auto& entry = images_[capture.key_];
    const auto  compatible = [&](const FrameTarget& candidate) {
        return candidate.size_ == size && candidate.hdr_ == hdr;
    };
    // Reuse the recorded index for repeated writes of the same format. The Vulkan tracker
    // must see one index per image when a later pass samples it and a new save overwrites it.
    if (!entry.staged_ || !compatible(frame.targets_[*entry.staged_])) {
        const bool  first = !entry.staged_;
        const bool  reuse = first && !preview_ && entry.spare_.image_ && compatible(entry.spare_);
        const auto  next  = static_cast<unsigned>(frame.targets_.size());
        FrameTarget target{.size_ = size, .hdr_ = hdr};
        // Never write the published image in place. Preview uses unshared transient attachments.
        if (!preview_) {
            target.image_       = reuse ? entry.spare_.image_ : std::make_shared<const std::byte>();
            target.initialized_ = reuse;
        }
        frame.targets_.push_back(std::move(target));
        if (first) {
            pending_.push_back(&entry);
        }
        entry.staged_ = next;
    }
    entry.staged_srgb_ = srgb;
    return *entry.staged_;
}

/**
 * @brief Borrow the latest capture visible at the current position in the frame.
 * @param frame Submission to which any previously published attachment is added.
 * @param capture Shared logical identity of the image to sample.
 * @param includeStaged Whether the recorded producer can already be sampled.
 * @return Its existing or newly recorded frame index, or no value before the first save.
 */
std::optional<unsigned> SavedTargets::Sample(
    Frame& frame, const PostCapture& capture, bool includeStaged) const {
    const auto item = images_.find(capture.key_);
    if (item == images_.end()) {
        return std::nullopt;
    }
    const auto& entry = item->second;
    // A cube capture samples the previously accepted state while it paints the next version.
    if (includeStaged && entry.staged_) {
        return entry.staged_;
    }
    if (!entry.published_.image_) {
        return std::nullopt;
    }
    const auto target =
        std::ranges::find(frame.targets_, entry.published_.image_, &FrameTarget::image_);
    const auto index = static_cast<unsigned>(target - frame.targets_.begin());
    if (target == frame.targets_.end()) {
        frame.targets_.push_back(entry.published_);
    }
    return index;
}

/**
 * @brief Find the snapshot from the last successful submission for this name.
 * @param capture Shared logical identity of the requested image.
 * @return Published record, or null until the first successful save.
 */
const SavedTarget* SavedTargets::Published(const PostCapture& capture) const {
    const auto item = images_.find(capture.key_);
    return item != images_.end() && item->second.published_.image_ ? &item->second : nullptr;
}

/**
 * @brief Accept all the frame's final copies or retain the previously published pixels.
 * @param frame Submission containing the staged image records.
 * @param submitted Whether the backend accepted its GPU work.
 * @param mayHaveFailedWrites Whether failure could have left a spare image in an unknown layout.
 */
void SavedTargets::Finish(const Frame& frame, bool submitted, bool mayHaveFailedWrites) noexcept {
    for (auto* entry : pending_) {
        if (!preview_ && submitted) {
            entry->spare_                  = std::move(entry->published_);
            entry->published_              = frame.targets_[*entry->staged_];
            entry->published_.initialized_ = true;
            entry->srgb_                   = entry->staged_srgb_;
        } else if (!preview_ && mayHaveFailedWrites) {
            entry->spare_ = {};
        }
        entry->staged_.reset();
    }
    pending_.clear();
}

}  // namespace XOS::Nerion::Detail
