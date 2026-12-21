/**
 * @file tree-visibility.cc
 * @brief Maintains preorder visibility without enumerating an expanded or collapsed subtree.
 */

#include "tree-visibility.h"

#include <algorithm>
#include <bit>

namespace XOS::UI::Detail {

/**
 * @brief Build leaves from the initial blocked depths and aggregate their parent intervals.
 * @param hidden Number of collapsed ancestors per node.
 * @param enabled Whether each node can receive interaction.
 */
void TreeVisibility::Reset(
    std::span<const std::int32_t> hidden,
    std::span<const std::uint8_t> enabled) {
    width_ = std::bit_ceil(std::max(std::size_t{1}, hidden.size()));
    segments_.assign(2 * width_, {});
    for (std::size_t i = 0; i < hidden.size(); ++i) {
        segments_[width_ + i] = {0, hidden[i], 1, enabled[i]};
    }
    for (auto node = width_ - 1; node != 0; --node) {
        Merge(node);
    }
}

/**
 * @brief Merge minimums while ignoring unused leaves beyond the model boundary.
 * @param node Parent interval.
 */
void TreeVisibility::Merge(std::size_t node) noexcept {
    auto&       segment = segments_[node];
    const auto& left    = segments_[2 * node];
    const auto& right   = segments_[2 * node + 1];
    if (left.count_ == 0 || right.count_ == 0) {
        const auto& occupied   = left.count_ ? left : right;
        segment.minimum_       = segment.offset_ + occupied.minimum_;
        segment.count_         = occupied.count_;
        segment.enabled_count_ = occupied.enabled_count_;
        return;
    }
    const auto minimum = std::min(left.minimum_, right.minimum_);
    segment.minimum_   = segment.offset_ + minimum;
    segment.count_     = (left.minimum_ == minimum ? left.count_ : 0) +
                     (right.minimum_ == minimum ? right.count_ : 0);
    segment.enabled_count_ = (left.minimum_ == minimum ? left.enabled_count_ : 0) +
                             (right.minimum_ == minimum ? right.enabled_count_ : 0);
}

/**
 * @brief Adjust the number of collapsed ancestors across one nonempty subtree interval.
 * @param first Inclusive preorder index.
 * @param end Exclusive preorder index.
 * @param delta Signed expansion or collapse adjustment.
 */
void TreeVisibility::Add(std::size_t first, std::size_t end, std::int32_t delta) noexcept {
    if (first < end) {
        AddTo(1, 0, width_, first, end, delta);
    }
}

/**
 * @brief Apply covered segments directly and descend only the interval's boundaries.
 * @param node Current segment.
 * @param begin Segment start.
 * @param end Segment end.
 * @param first Update start.
 * @param last Update end.
 * @param delta Depth adjustment.
 */
void TreeVisibility::AddTo(
    std::size_t  node,
    std::size_t  begin,
    std::size_t  end,
    std::size_t  first,
    std::size_t  last,
    std::int32_t delta) noexcept {
    if (first <= begin && end <= last) {
        segments_[node].offset_ += delta;
        segments_[node].minimum_ += delta;
        return;
    }
    const auto middle = begin + (end - begin) / 2;
    if (first < middle) {
        AddTo(2 * node, begin, middle, first, last, delta);
    }
    if (last > middle) {
        AddTo(2 * node + 1, middle, end, first, last, delta);
    }
    Merge(node);
}

/**
 * @brief Count unblocked leaves given the offsets of all enclosing segments.
 * @param node Segment index.
 * @param offset Sum of enclosing offsets.
 * @param enabledOnly Count only interactive rows.
 * @return Number of visible leaves.
 */
std::size_t TreeVisibility::Visible(std::size_t node, std::int32_t offset, bool enabledOnly)
    const noexcept {
    const auto& segment = segments_[node];
    if (segment.minimum_ + offset != 0) {
        return 0;
    }
    return enabledOnly ? segment.enabled_count_ : segment.count_;
}

/**
 * @brief Update one leaf's participation in the enabled projection.
 * @param index Preorder index.
 * @param enabled New interaction state.
 */
void TreeVisibility::SetEnabled(std::size_t index, bool enabled) noexcept {
    auto node                      = width_ + index;
    segments_[node].enabled_count_ = static_cast<std::uint32_t>(enabled);
    for (node /= 2; node != 0; node /= 2) {
        Merge(node);
    }
}

/**
 * @brief Count the currently visible rows.
 * @param enabledOnly Count only interactive rows.
 * @return Number of visible nodes.
 */
std::size_t TreeVisibility::Count(bool enabledOnly) const noexcept {
    return width_ == 0 ? 0 : Visible(1, 0, enabledOnly);
}

/**
 * @brief Descend by each left interval's visible count.
 * @param rank Valid visible row index.
 * @param enabledOnly Count only interactive rows.
 * @return Preorder node index.
 */
std::size_t TreeVisibility::Select(std::size_t rank, bool enabledOnly) const noexcept {
    std::size_t  node   = 1;
    std::int32_t offset = 0;
    while (node < width_) {
        offset += segments_[node].offset_;
        node *= 2;
        const auto left = Visible(node, offset, enabledOnly);
        if (rank >= left) {
            rank -= left;
            ++node;
        }
    }
    return node - width_;
}

/**
 * @brief Count visible leaves before this index on the path from the root.
 * @param index Valid preorder index.
 * @param enabledOnly Count only interactive rows.
 * @return Visible rank or no rank outside the projection.
 */
std::optional<std::size_t> TreeVisibility::Rank(std::size_t index, bool enabledOnly)
    const noexcept {
    const auto [prefix, present] = Locate(index, enabledOnly);
    return present ? std::optional(prefix) : std::nullopt;
}

/**
 * @brief Measure a prefix without requiring a selectable leaf at the boundary.
 * @param index Preorder boundary.
 * @param enabledOnly Count only interactive rows.
 * @return Number of participating rows preceding the boundary.
 */
std::size_t TreeVisibility::CountBefore(std::size_t index, bool enabledOnly) const noexcept {
    return index >= width_ ? Count(enabledOnly) : Locate(index, enabledOnly).first;
}

/**
 * @brief Measure rank and membership by accumulating the preceding left segments.
 * @param index Preorder boundary within physical capacity.
 * @param enabledOnly Count only interactive rows.
 * @return Prefix count and membership of the leaf.
 */
std::pair<std::size_t, bool> TreeVisibility::Locate(std::size_t index, bool enabledOnly)
    const noexcept {
    const auto   leaf   = index + width_;
    std::size_t  rank   = 0;
    std::size_t  node   = 1;
    std::int32_t offset = 0;
    for (auto bit = width_ / 2; bit != 0; bit /= 2) {
        offset += segments_[node].offset_;
        node *= 2;
        if ((leaf & bit) != 0) {
            rank += Visible(node, offset, enabledOnly);
            ++node;
        }
    }
    return {rank, Visible(node, offset, enabledOnly) == 1};
}

}
