/**
 * @file tree-model.h
 * @brief Defines the compact node and disclosure index behind TreeView.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_CONTAINER_TREE_MODEL_H
#define NXR_UI_VIEW_CONTROLLER_CONTAINER_TREE_MODEL_H

#include "tree-node.h"
#include "tree-visibility.h"

#include <functional>
#include <limits>
#include <memory>
#include <unordered_map>

namespace XOS::UI::Detail {

/**
 * @brief Stores a validated preorder snapshot with an indexed visible projection.
 */
class TreeModel {
public:

    /**
     * @brief Invalid node index used for a root's missing parent.
     */
    static constexpr auto no_node_ = std::numeric_limits<std::uint32_t>::max();

    /**
     * @brief Build parent links, subtree boundaries and initial disclosure without recursion.
     * @param nodes Borrowed snapshot, copied on success.
     * @return Model, or null for repeated IDs, invalid depth or excessive row count.
     */
    [[nodiscard]] static std::unique_ptr<TreeModel> Create(std::span<const TreeNode> nodes);

    /**
     * @brief Look up a node's position by its stable application ID.
     * @param id Node ID.
     * @return Preorder index, or no_node_ when absent.
     */
    [[nodiscard]] std::uint32_t Find(std::uint64_t id) const noexcept;

    /**
     * @brief Get the state of a known node.
     * @param index Valid preorder index.
     * @return Node data, including the current expanded state.
     */
    [[nodiscard]] const TreeNode& Get(std::uint32_t index) const noexcept;

    /**
     * @brief Resolve the immediate parent.
     * @param index Valid preorder index.
     * @return Parent index, or no_node_ for a root.
     */
    [[nodiscard]] std::uint32_t Parent(std::uint32_t index) const noexcept;

    /**
     * @brief Identify nodes that have children in this snapshot.
     * @param index Valid preorder index.
     * @return True for a branch.
     */
    [[nodiscard]] bool HasChildren(std::uint32_t index) const noexcept;

    /**
     * @brief Identify actual branches and nodes whose children can be loaded on demand.
     * @param index Valid preorder index.
     * @return True when the node can show disclosure.
     */
    [[nodiscard]] bool CanExpand(std::uint32_t index) const noexcept;

    /**
     * @brief Test whether a node belongs to the branch's descendant interval.
     * @param branch Valid branch index.
     * @param index Candidate node, possibly no_node_.
     * @return True for strict descendants.
     */
    [[nodiscard]] bool Contains(std::uint32_t branch, std::uint32_t index) const noexcept;

    /**
     * @brief Read the preorder boundary immediately after a subtree.
     * @param index Valid preorder index.
     * @return Exclusive boundary.
     */
    [[nodiscard]] std::uint32_t End(std::uint32_t index) const noexcept;

    /**
     * @brief Change an existing branch's disclosure state.
     * @param index Valid branch index.
     * @param expanded Requested state.
     */
    void SetExpanded(std::uint32_t index, bool expanded) noexcept;

    /**
     * @brief Change the enabled state and update the keyboard navigation projection.
     * @param index Valid preorder index.
     * @param enabled Requested interaction state.
     */
    void SetEnabled(std::uint32_t index, bool enabled) noexcept;

    /**
     * @brief Open every ancestor of a node in one indexed projection change.
     * @param index Valid preorder index.
     * @param beforeExpose Optional observer of the outermost ancestor before it opens.
     * @return Earliest changed row, or no value if already disclosed.
     */
    [[nodiscard]] std::optional<std::size_t> Reveal(
        std::uint32_t                             index,
        const std::function<void(std::uint32_t)>& beforeExpose = {});

    /**
     * @brief Count logical nodes, including hidden descendants.
     * @return Total snapshot size.
     */
    [[nodiscard]] std::size_t Size() const noexcept;

    /**
     * @brief True when the stable ID is the first ID plus the preorder index.
     * @return True when the tree model has consecutive ids.
     */
    [[nodiscard]] bool HasConsecutiveIds() const noexcept {
        return consecutive_ids_;
    }

    /**
     * @brief Count rows in the visible projection.
     * @param enabledOnly Count only interactive rows.
     * @return Visible model size.
     */
    [[nodiscard]] std::size_t VisibleCount(bool enabledOnly = false) const noexcept;

    /**
     * @brief Resolve the logical index of a displayed row.
     * @param rank Valid visible row.
     * @param enabledOnly Count only interactive rows.
     * @return Preorder index.
     */
    [[nodiscard]] std::uint32_t Select(std::size_t rank, bool enabledOnly = false) const noexcept;

    /**
     * @brief Resolve the displayed row of a logical node.
     * @param index Valid preorder index.
     * @param enabledOnly Count only interactive rows.
     * @return Visible rank, or no value outside the projection.
     */
    [[nodiscard]] std::optional<std::size_t> Rank(std::uint32_t index, bool enabledOnly = false)
        const noexcept;

    /**
     * @brief Count enabled visible rows before an arbitrary preorder boundary.
     * @param index Preorder boundary, including Size().
     * @return Prefix count in the interactive projection.
     */
    [[nodiscard]] std::size_t CountEnabledBefore(std::uint32_t index) const noexcept;

    /**
     * @brief Advance from a visible preorder entry without descending a collapsed branch.
     * @param index Valid visible preorder index.
     * @return Next visible preorder index or Size().
     */
    [[nodiscard]] std::uint32_t NextVisible(std::uint32_t index) const noexcept;

    /**
     * @brief Visit previously visible ranges without rebuilding the old hierarchy.
     * @param change Description of the committed model change.
     * @param skip Skip.
     * @param visit Visitor returning false to stop enumeration.
     */
    template <class Visitor>
    void PreviousSpans(TreeVisibility::Disclosure change, std::size_t skip, Visitor visit) const {
        visibility_.PreviousSpans(change, skip, visit);
    }

private:

    /**
     * @brief Snapshot entry with links stored as compact preorder offsets.
     */
    struct Entry {
        /**
         * @brief Public identity, depth and disclosure state.
         */
        TreeNode node_;

        /**
         * @brief Immediate parent in the snapshot.
         */
        std::uint32_t parent_;

        /**
         * @brief Exclusive end position for this subtree.
         */
        std::uint32_t end_;
    };

    /**
     * @brief Build the visibility counts from the stored topology and disclosure states.
     */
    void RebuildVisibility();

    /**
     * @brief Topology and disclosure states in preorder.
     */
    std::vector<Entry> entries_;

    /**
     * @brief Whether identity lookup can use offsets from a contiguous range.
     */
    bool consecutive_ids_ = true;

    /**
     * @brief Lookup by stable ID, independent of current row visibility.
     */
    std::unordered_map<std::uint64_t, std::uint32_t> indices_;

    /**
     * @brief Rank, selection and range updates for visible rows.
     */
    TreeVisibility visibility_;
};

}

#endif
