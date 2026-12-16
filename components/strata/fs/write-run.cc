/**
 * @file write-run.cc
 * @brief Materialize page descriptors for a buffered sequential extent.
 */

#include "write-run.h"

#include <algorithm>
#include <cstring>

namespace XOS::Strata::Detail {

/**
 * @brief Copy at most two contiguous portions of a validated file range.
 * @param output Destination of at least count bytes.
 * @param count Number of visible bytes.
 * @param offset Logical byte offset from the start of the image.
 */
void WriteRun::CopyOut(unsigned char* output, std::size_t count, std::size_t offset)
    const noexcept {
    if (offset < image_.size()) {
        const auto first = std::min(count, image_.size() - offset);
        std::memcpy(output, image_.data() + offset, first);
        count -= first;
        offset += first;
        output += first;
    }
    if (count) {
        std::memcpy(output, scratch_.front().inputs_.data() + (offset - image_.size()), count);
    }
}

/**
 * @brief Apply an overwrite to the prefix, continuation or both.
 * @param input Source of at least count bytes.
 * @param count Number of replacement bytes.
 * @param offset Logical byte offset from the start of the image.
 */
void WriteRun::CopyIn(const unsigned char* input, std::size_t count, std::size_t offset) noexcept {
    if (offset < image_.size()) {
        const auto first = std::min(count, image_.size() - offset);
        std::memcpy(image_.data() + offset, input, first);
        count -= first;
        offset += first;
        input += first;
    }
    if (count) {
        std::memcpy(scratch_.front().inputs_.data() + (offset - image_.size()), input, count);
    }
}

/**
 * @brief Index only uniform aligned cells, never approximating a partial overlap.
 * @param span Logical page size.
 * @param offset Absolute read position.
 * @param count Nonempty, EOF-clipped byte count.
 * @return Positive one-based input offset, zero for a miss or negative for ordered replay.
 */
Number WriteRun::Locate(Number span, Number offset, std::size_t count) {
    if (!HasEdits()) {
        return -1;
    }
    auto&            state  = scratch_.front();
    constexpr Number kWidth = cell_bytes_;
    if (state.indexed_ == SIZE_MAX || state.edits_.size() < 4 || span % kWidth ||
        count > static_cast<std::size_t>(kWidth - offset % kWidth)) {
        return -1;
    }

    /*
     * Replaying a sorted prefix can reorder records relative to the last
     * lookup. Start over in that case. A one-off read of a huge sparse file
     * must never allocate a table proportional to its logical size.
     */
    const auto size = static_cast<std::size_t>((size_ - 1) / kWidth + 1);
    if (size > 4096 || size > state.inputs_.size() / (32 * sizeof(std::uint32_t))) {
        return -1;
    }
    if (state.indexed_ < state.sorted_) {
        state.indexed_ = 0;
    }
    if (!state.indexed_) {
        state.cells_.assign(size, 0);
    } else if (size > state.cells_.size()) {
        state.cells_.resize(size);
    }
    for (; state.indexed_ < state.edits_.size(); ++state.indexed_) {
        const auto& edit = state.edits_[state.indexed_];
        if (edit.count_ != kWidth || edit.start_ % kWidth) {
            state.indexed_ = SIZE_MAX;
            return -1;
        }
        state.cells_[(edit.page_ * span + edit.start_) / kWidth] = edit.source_ + 1;
    }
    const auto position = state.cells_[offset / kWidth];
    return position ? position + offset % kWidth : 0;
}

/**
 * @brief Expand a contiguous append only when the merge or an overlapping edit needs records.
 * @param span Logical page width in bytes.
 */
void WriteRun::IndexStream(Number span) {
    if (linear_ < 0 || HasEdits()) {
        return;
    }
    auto& state = Scratch();
    state.edits_.reserve(state.inputs_.size() / span);
    for (Number pos = 0; pos < static_cast<Number>(state.inputs_.size()); pos += span) {
        state.edits_.push_back(
            {(linear_ + pos) / span,
             0,
             static_cast<std::uint32_t>(pos),
             static_cast<std::uint32_t>(span)});
    }
    state.sorted_ = state.edits_.size();
}

}
