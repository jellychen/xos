/**
 * @file tree-model.cc
 * @brief Builds a preorder snapshot and updates disclosure without walking descendants.
 */

#include "tree-model.h"

#include <array>

namespace XOS::UI::Detail {

/**
 * @brief Infer parents and close subtree intervals in a single forward pass.
 * @param nodes Preorder data supplied by the application.
 * @return Model, or null for an invalid snapshot.
 */
std::unique_ptr<TreeModel> TreeModel::Create(std::span<const TreeNode> nodes) {
    if (nodes.size() > std::numeric_limits<std::int32_t>::max()) {
        return {};
    }

    auto       model = std::make_unique<TreeModel>();
    const auto size  = static_cast<std::uint32_t>(nodes.size());
    model->entries_.reserve(size);

    /*
     * Dense IDs need neither a hash table nor a heap node per row. A sparse
     * snapshot still validates every ID and uses the normal lookup index.
     */
    for (std::uint32_t i = 0; i < size; ++i) {
        if (nodes[i].id_ < nodes.front().id_ || nodes[i].id_ - nodes.front().id_ != i) {
            model->consecutive_ids_ = false;
            model->indices_.reserve(size);
            break;
        }
    }
    auto parent = no_node_;
    for (std::uint32_t index = 0; index < size; ++index) {
        const auto& source = nodes[index];
        while (parent != no_node_ && model->entries_[parent].node_.depth_ >= source.depth_) {
            auto& closed = model->entries_[parent];
            closed.end_  = index;
            parent       = closed.parent_;
        }
        const auto depth = parent == no_node_ ? 0 : model->entries_[parent].node_.depth_ + 1;
        if (source.depth_ != depth ||
            (!model->consecutive_ids_ && !model->indices_.emplace(source.id_, index).second)) {
            return {};
        }
        model->entries_.push_back({source, parent, size});
        parent = index;
    }
    model->RebuildVisibility();
    return model;
}

/**
 * @brief Resolve a stable ID even when its row is hidden.
 * @param id Application node identity.
 * @return Preorder index or no_node_.
 */
std::uint32_t TreeModel::Find(std::uint64_t id) const noexcept {
    if (consecutive_ids_) {
        if (entries_.empty() || id < entries_.front().node_.id_) {
            return no_node_;
        }
        const auto delta = id - entries_.front().node_.id_;
        return delta < entries_.size() ? static_cast<std::uint32_t>(delta) : no_node_;
    }
    const auto found = indices_.find(id);
    return found == indices_.end() ? no_node_ : found->second;
}

/**
 * @brief Read the current node state.
 * @param index Valid preorder index.
 * @return Node data.
 */
const TreeNode& TreeModel::Get(std::uint32_t index) const noexcept {
    return entries_[index].node_;
}

/**
 * @brief Look up a direct parent.
 * @param index Valid preorder index.
 * @return Parent index or no_node_.
 */
std::uint32_t TreeModel::Parent(std::uint32_t index) const noexcept {
    return entries_[index].parent_;
}

/**
 * @brief Check for a nonempty descendant interval.
 * @param index Valid preorder index.
 * @return True for a branch.
 */
bool TreeModel::HasChildren(std::uint32_t index) const noexcept {
    return entries_[index].end_ > index + 1;
}

/**
 * @brief Include empty, application-populated folders in disclosure.
 * @param index Valid preorder position.
 * @return True for present or potential children.
 */
bool TreeModel::CanExpand(std::uint32_t index) const noexcept {
    return HasChildren(index) || Get(index).expandable_;
}

/**
 * @brief Check containment using a preorder range.
 * @param branch Valid ancestor candidate.
 * @param index Descendant candidate.
 * @return True for strict descendants.
 */
bool TreeModel::Contains(std::uint32_t branch, std::uint32_t index) const noexcept {
    return branch < index && index < entries_[branch].end_;
}

/**
 * @brief Read the subtree's exclusive end position.
 * @param index Valid preorder index.
 * @return Exclusive boundary.
 */
std::uint32_t TreeModel::End(std::uint32_t index) const noexcept {
    return entries_[index].end_;
}

/**
 * @brief Apply the branch's disclosure delta to its descendants only.
 * @param index Valid branch index.
 * @param expanded New state.
 */
void TreeModel::SetExpanded(std::uint32_t index, bool expanded) noexcept {
    auto& entry = entries_[index];
    if (entry.node_.expanded_ != expanded) {
        entry.node_.expanded_ = expanded;
        visibility_.Add(index + 1, entry.end_, expanded ? -1 : 1);
    }
}

/**
 * @brief Update interaction state through the visibility index.
 * @param index Valid preorder index.
 * @param enabled Whether this node accepts interaction.
 */
void TreeModel::SetEnabled(std::uint32_t index, bool enabled) noexcept {
    entries_[index].node_.enabled_ = enabled;
    visibility_.SetEnabled(index, enabled);
}

/**
 * @brief Expose a hidden node by opening its ancestor chain without walking sibling nodes.
 * @param index Valid preorder index.
 * @param beforeExpose Observer invoked before the outermost ancestor opens.
 * @return Visible rank of the first altered ancestor, or no value when already visible.
 */
std::optional<std::size_t> TreeModel::Reveal(
    std::uint32_t                             index,
    const std::function<void(std::uint32_t)>& beforeExpose) {
    if (Rank(index)) {
        return std::nullopt;
    }

    /*
     * Short ancestor chains use indexed range updates. Beyond the break-even point,
     * rebuilding the counts once avoids depth multiplied by tree-index height.
     */
    std::array<std::uint32_t, 128> collapsed;
    std::size_t                    count     = 0;
    auto                           outermost = no_node_;
    for (auto parent = Parent(index); parent != no_node_; parent = Parent(parent)) {
        if (!Get(parent).expanded_) {
            if (count < collapsed.size()) {
                collapsed[count] = parent;
            }
            ++count;
            outermost = parent;
        }
    }
    const auto first = Rank(outermost);
    if (beforeExpose) {
        beforeExpose(outermost);
    }
    if (count <= collapsed.size()) {
        for (std::size_t i = 0; i < count; ++i) {
            SetExpanded(collapsed[i], true);
        }
    } else {
        for (auto parent = Parent(index); parent != no_node_; parent = Parent(parent)) {
            entries_[parent].node_.expanded_ = true;
        }
        RebuildVisibility();
    }
    return first;
}

/**
 * @brief Rebuild blocked depths iteratively from each node's already-visited parent.
 */
void TreeModel::RebuildVisibility() {
    std::vector<std::int32_t> hidden;
    hidden.reserve(entries_.size());
    std::vector<std::uint8_t> enabled;
    enabled.reserve(entries_.size());
    for (const auto& entry : entries_) {
        const auto parent = entry.parent_;
        hidden.push_back(parent == no_node_ ? 0 : hidden[parent] + !Get(parent).expanded_);
        enabled.push_back(entry.node_.enabled_);
    }
    visibility_.Reset(hidden, enabled);
}

/**
 * @brief Count all entries.
 * @return Logical snapshot size.
 */
std::size_t TreeModel::Size() const noexcept {
    return entries_.size();
}

/**
 * @brief Count entries included in the visible projection.
 * @param enabledOnly Count only interactive rows.
 * @return Number of logical list rows.
 */
std::size_t TreeModel::VisibleCount(bool enabledOnly) const noexcept {
    return visibility_.Count(enabledOnly);
}

/**
 * @brief Convert visible rank to preorder index.
 * @param rank Valid visible row.
 * @param enabledOnly Count only interactive rows.
 * @return Preorder index.
 */
std::uint32_t TreeModel::Select(std::size_t rank, bool enabledOnly) const noexcept {
    if (VisibleCount(enabledOnly) == entries_.size()) {
        return static_cast<std::uint32_t>(rank);
    }
    return static_cast<std::uint32_t>(visibility_.Select(rank, enabledOnly));
}

/**
 * @brief Convert preorder index to visible rank when available.
 * @param index Valid preorder index.
 * @param enabledOnly Count only interactive rows.
 * @return Visible rank or no value.
 */
std::optional<std::size_t> TreeModel::Rank(std::uint32_t index, bool enabledOnly) const noexcept {
    if (index >= entries_.size()) {
        return {};
    }
    if (VisibleCount(enabledOnly) == entries_.size()) {
        return index;
    }
    return visibility_.Rank(index, enabledOnly);
}

/**
 * @brief Count enabled visible nodes before a preorder boundary.
 * @param index Inclusive boundary of the following span.
 * @return Number of preceding interactive rows.
 */
std::size_t TreeModel::CountEnabledBefore(std::uint32_t index) const noexcept {
    if (index <= entries_.size() && VisibleCount(true) == entries_.size()) {
        return index;
    }
    return visibility_.CountBefore(index, true);
}

/**
 * @brief Step through visible positions without rank lookup on each item.
 * @param index Valid visible node.
 * @return Next visible location or the model end.
 */
std::uint32_t TreeModel::NextVisible(std::uint32_t index) const noexcept {
    return Get(index).expanded_ ? index + 1 : End(index);
}

}
