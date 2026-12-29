/**
 * @file tree-visibility.h
 * @brief Indexes visible nodes by counting collapsed ancestors over preorder intervals.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_CONTAINER_TREE_VISIBILITY_H
#define NXR_UI_VIEW_CONTROLLER_CONTAINER_TREE_VISIBILITY_H

#include "tree-disclosure.h"
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace XOS::UI::Detail {

/**
 * @brief Segment index with logarithmic interval updates, rank and selection.
 */
class TreeVisibility {
public:

    /**
     * @brief Build the index in linear time.
     * @param hidden Number of collapsed ancestors for each preorder position.
     * @param enabled Enabled flags in the same preorder.
     */
    void Reset(std::span<const std::int32_t> hidden, std::span<const std::uint8_t> enabled);

    /**
     * @brief Update the blocked depths in one subtree.
     * @param first Inclusive preorder index.
     * @param end Exclusive preorder index.
     * @param delta One when collapsing, minus one when expanding.
     */
    void Add(std::size_t first, std::size_t end, std::int32_t delta) noexcept;

    /**
     * @brief Update the enabled projection for one node without changing visibility.
     * @param index Preorder index.
     * @param enabled Row interaction state.
     */
    void SetEnabled(std::size_t index, bool enabled) noexcept;

    /**
     * @brief Count the visible nodes.
     * @param enabledOnly Count only interactive rows.
     * @return Number of leaves with no collapsed ancestor.
     */
    [[nodiscard]] std::size_t Count(bool enabledOnly = false) const noexcept;

    /**
     * @brief Find a visible node by its displayed position.
     * @param rank Valid zero-based visible row.
     * @param enabledOnly Count only interactive rows.
     * @return Preorder index.
     */
    [[nodiscard]] std::size_t Select(std::size_t rank, bool enabledOnly = false) const noexcept;

    /**
     * @brief Find the displayed position of a logical node.
     * @param index Valid preorder index.
     * @param enabledOnly Count only interactive rows.
     * @return Zero-based visible rank, or no value outside the projection.
     */
    [[nodiscard]] std::optional<std::size_t> Rank(std::size_t index, bool enabledOnly = false)
        const noexcept;

    /**
     * @brief Count rows strictly before an arbitrary preorder boundary.
     * @param index Preorder boundary, including the end of the model.
     * @param enabledOnly Count only interactive rows.
     * @return Prefix row count.
     */
    [[nodiscard]] std::size_t CountBefore(std::size_t index, bool enabledOnly) const noexcept;

    /*
     * A single disclosure affects only one subtree. Undo its depth delta while
     * reading the previous order, without modifying or copying this index.
     */
    using Disclosure = Detail::TreeDisclosure;

    /**
     * @brief Entirely covered segments contribute their old visible count in O(1).
     * A single lookup visits only the two range boundaries and the target path.
     * @param change Description of the committed model change.
     * @param skip Skip.
     * @param visit Visitor returning false to stop enumeration.
     */
    template <class Visitor>
    void PreviousSpans(Disclosure change, std::size_t skip, Visitor visit) const {
        const auto walk = [&](const auto&  self,
                              std::size_t  node,
                              std::size_t  first,
                              std::size_t  length,
                              std::int32_t offset) -> bool {
            const auto end    = first + length;
            const bool inside = change.first_ <= first && end <= change.end_;
            if (inside || end <= change.first_ || first >= change.end_) {
                const auto count = Visible(node, offset + (inside ? change.delta_ : 0), false);
                if (count <= skip) {
                    skip -= count;
                    return true;
                }
                if (count == length) {
                    auto start = first + skip;
                    skip       = 0;
                    return visit(start, end);
                }
            }
            const auto half = length / 2;
            offset += segments_[node].offset_;
            return self(self, node * 2, first, half, offset) &&
                   self(self, node * 2 + 1, first + half, half, offset);
        };
        if (width_) {
            walk(walk, 1, 0, width_, 0);
        }
    }

private:

    /**
     * @brief Minimum blocked depth and its multiplicity for an indexed interval.
     */
    struct Segment {
        /**
         * @brief Pending depth delta owned by this interval.
         */
        std::int32_t offset_ = 0;

        /**
         * @brief Smallest blocked depth before applying ancestor offsets.
         */
        std::int32_t minimum_ = 0;

        /**
         * @brief Leaves at the minimum. Zero denotes padding outside the snapshot.
         */
        std::uint32_t count_ = 0;

        /**
         * @brief Enabled leaves in this interval at its minimum blocked depth.
         */
        std::uint32_t enabled_count_ = 0;
    };

    /**
     * @brief Recombine a segment after one of its children changes.
     * @param node Index of an internal segment.
     */
    void Merge(std::size_t node) noexcept;

    /**
     * @brief Apply a depth delta within an intersecting segment.
     * @param node Current segment index.
     * @param begin Segment start.
     * @param end Segment end.
     * @param first Update start.
     * @param last Update end.
     * @param delta Depth change.
     */
    void AddTo(
        std::size_t  node,
        std::size_t  begin,
        std::size_t  end,
        std::size_t  first,
        std::size_t  last,
        std::int32_t delta) noexcept;

    /**
     * @brief Count the visible leaves in a segment with its external offsets.
     * @param node Segment index.
     * @param offset Offset accumulated above this segment.
     * @param enabledOnly Count only interactive rows.
     * @return Visible count.
     */
    [[nodiscard]] std::size_t Visible(std::size_t node, std::int32_t offset, bool enabledOnly)
        const noexcept;

    /**
     * @brief Measure the prefix and membership in one walk through the index.
     * @param index Boundary below the physical leaf capacity.
     * @param enabledOnly Count only interactive rows.
     * @return Prefix count and whether this leaf participates.
     */
    [[nodiscard]] std::pair<std::size_t, bool> Locate(std::size_t index, bool enabledOnly)
        const noexcept;

    /**
     * @brief Binary segment tree in heap order with leaves beginning at width_.
     */
    std::vector<Segment> segments_;

    /**
     * @brief Power-of-two leaf capacity.
     */
    std::size_t width_ = 0;
};

}

#endif
