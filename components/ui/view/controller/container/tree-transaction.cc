/**
 * @file tree-transaction.cc
 * @brief Applies tree splices using indexed sibling links before one preorder traversal.
 */

#include "tree-transaction.h"

#include "tree-model.h"

#include <limits>
#include <unordered_map>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Staging arena for ordered tree operations, with an invisible root at index zero.
 */
class TreeTransaction {
public:

    /**
     * @brief Copy topology and index the live nodes once at the start of a batch.
     * @param model Current snapshot, or null for an empty forest.
     */
    explicit TreeTransaction(const TreeModel* model) {
        if (!model) {
            return;
        }
        entries_.reserve(model->Size() + 1);
        indices_.reserve(model->Size());
        for (std::uint32_t index = 0; index < model->Size(); ++index) {
            const auto parent = model->Parent(index);
            Add(model->Get(index), parent == TreeModel::no_node_ ? 0 : parent + 1, 0);
        }
    }

    /**
     * @brief Resolve and apply a single mutation against the staged tree.
     * @param edit Mutation requested by the caller.
     * @return True when the staged result is valid.
     */
    bool Apply(const TreeEdit& edit) {
        const auto target = edit.target_ ? Find(*edit.target_) : 0;
        if (edit.target_ && target == 0) {
            return false;
        }
        if (edit.kind_ == TreeEdit::Kind::CLEAR_CHILDREN) {
            if (target == 0) {
                return false;
            }
            while (entries_[target].first_ != 0) {
                Erase(entries_[target].first_);
            }
            return true;
        }
        if (edit.kind_ == TreeEdit::Kind::REMOVE || edit.kind_ == TreeEdit::Kind::REPLACE) {
            if (target == 0) {
                return false;
            }
            const auto parent = entries_[target].parent_;
            const auto next   = entries_[target].next_;
            Erase(target);
            return edit.kind_ == TreeEdit::Kind::REMOVE || Insert(edit.nodes_, parent, next);
        }

        std::uint32_t parent = target;
        std::uint32_t before = 0;
        if (target != 0 && edit.placement_ != TreePlacement::INSIDE) {
            parent = entries_[target].parent_;
            before = edit.placement_ == TreePlacement::BEFORE ? target : entries_[target].next_;
        }
        if (edit.kind_ == TreeEdit::Kind::INSERT) {
            if (!Insert(edit.nodes_, parent, before)) {
                return false;
            }
            if (target != 0 && parent == target && edit.expand_target_) {
                entries_[target].node_.expanded_ = true;
            }
            return true;
        }
        if (edit.kind_ != TreeEdit::Kind::MOVE) {
            return false;
        }
        const auto source = Find(edit.source_);
        if (source == 0 || source == target) {
            return false;
        }
        for (auto ancestor = parent; ancestor != 0; ancestor = entries_[ancestor].parent_) {
            if (ancestor == source) {
                return false;
            }
        }
        if (before != source) {
            Detach(source);
            Link(source, parent, before);
        }
        if (target != 0 && parent == target && edit.expand_target_) {
            entries_[target].node_.expanded_ = true;
        }
        return true;
    }

    /**
     * @brief Traverse surviving links iteratively and derive all new depths.
     * @return Compact preorder snapshot ready to publish.
     */
    [[nodiscard]] std::vector<TreeNode> Finish() const {
        std::vector<TreeNode> nodes;
        nodes.reserve(indices_.size());
        std::uint32_t depth   = 0;
        auto          current = entries_[0].first_;
        while (current != 0) {
            const auto& entry = entries_[current];
            auto        node  = entry.node_;
            node.depth_       = depth;
            nodes.push_back(node);
            if (entry.first_ != 0) {
                current = entry.first_;
                ++depth;
                continue;
            }
            while (current != 0 && entries_[current].next_ == 0) {
                current = entries_[current].parent_;
                if (current != 0) {
                    --depth;
                }
            }
            current = entries_[current].next_;
        }
        return nodes;
    }

private:

    /**
     * @brief Arena slot containing sibling and child endpoints for constant-time splicing.
     */
    struct Entry {
        /**
         * @brief Node identity and disclosure state.
         */
        TreeNode node_{};

        /**
         * @brief Immediate parent slot.
         */
        std::uint32_t parent_ = 0;

        /**
         * @brief Previous sibling slot, or zero.
         */
        std::uint32_t previous_ = 0;

        /**
         * @brief Next sibling slot, or zero.
         */
        std::uint32_t next_ = 0;

        /**
         * @brief First child slot, or zero.
         */
        std::uint32_t first_ = 0;

        /**
         * @brief Last child slot, or zero.
         */
        std::uint32_t last_ = 0;
    };

    /**
     * @brief Resolve a live ID in the staged model.
     * @param id Node ID.
     * @return Nonzero slot, or zero when absent.
     */
    [[nodiscard]] std::uint32_t Find(std::uint64_t id) const noexcept {
        const auto found = indices_.find(id);
        return found == indices_.end() ? 0 : found->second;
    }

    /**
     * @brief Place a detached slot before a sibling, or at the end of its parent's children.
     * @param index Detached slot.
     * @param parent Destination parent, including the invisible root.
     * @param before Following sibling or zero.
     */
    void Link(std::uint32_t index, std::uint32_t parent, std::uint32_t before) noexcept {
        auto&      entry    = entries_[index];
        auto&      owner    = entries_[parent];
        const auto previous = before != 0 ? entries_[before].previous_ : owner.last_;
        entry.parent_       = parent;
        entry.previous_     = previous;
        entry.next_         = before;
        (previous != 0 ? entries_[previous].next_ : owner.first_) = index;
        (before != 0 ? entries_[before].previous_ : owner.last_)  = index;
    }

    /**
     * @brief Unlink one subtree root without changing its descendants.
     * @param index Linked subtree root.
     */
    void Detach(std::uint32_t index) noexcept {
        auto&      entry                                          = entries_[index];
        auto&      owner                                          = entries_[entry.parent_];
        const auto previous                                       = entry.previous_;
        const auto next                                           = entry.next_;
        (previous != 0 ? entries_[previous].next_ : owner.first_) = next;
        (next != 0 ? entries_[next].previous_ : owner.last_)      = previous;
    }

    /**
     * @brief Create and link a node whose identity is already known to be unique.
     * @param node Data copied into the arena.
     * @param parent Destination parent.
     * @param before Following sibling or zero.
     * @return Inserted slot.
     */
    std::uint32_t Add(TreeNode node, std::uint32_t parent, std::uint32_t before) {
        const auto index = static_cast<std::uint32_t>(entries_.size());
        entries_.push_back({.node_ = node});
        indices_.emplace(node.id_, index);
        Link(index, parent, before);
        return index;
    }

    /**
     * @brief Insert a validated relative preorder forest into the staging topology.
     * @param nodes Borrowed forest.
     * @param parent Destination parent.
     * @param before Following sibling or zero.
     * @return True for a valid forest without conflicting IDs.
     */
    bool Insert(std::span<const TreeNode> nodes, std::uint32_t parent, std::uint32_t before) {
        if (nodes.size() > std::numeric_limits<std::int32_t>::max() - indices_.size() ||
            nodes.size() > std::numeric_limits<std::uint32_t>::max() - entries_.size()) {
            return false;
        }
        std::vector<std::uint32_t> path;
        for (const auto& node : nodes) {
            if (node.depth_ > path.size() || Find(node.id_) != 0) {
                return false;
            }
            path.resize(node.depth_);
            const auto index = path.empty() ? Add(node, parent, before) : Add(node, path.back(), 0);
            path.push_back(index);
        }
        return true;
    }

    /**
     * @brief Detach a subtree and remove its IDs in a stack-safe traversal.
     * @param root Subtree root to remove.
     */
    void Erase(std::uint32_t root) {
        Detach(root);
        auto current = root;
        for (;;) {
            const auto& entry = entries_[current];
            indices_.erase(entry.node_.id_);
            if (entry.first_ != 0) {
                current = entry.first_;
                continue;
            }
            while (current != root && entries_[current].next_ == 0) {
                current = entries_[current].parent_;
            }
            if (current == root) {
                break;
            }
            current = entries_[current].next_;
        }
    }

    /**
     * @brief Arena with stable indices throughout a batch.
     */
    std::vector<Entry> entries_{{}};

    /**
     * @brief Maps only live IDs to slots.
     */
    std::unordered_map<std::uint64_t, std::uint32_t> indices_;
};

}

/**
 * @brief Stage each operation and derive the final preorder sequence once.
 * @param model Current logical model.
 * @param edits Ordered changes.
 * @return Replacement snapshot or no value if any operation was invalid.
 */
std::optional<std::vector<TreeNode>> ApplyTreeEdits(
    const TreeModel*          model,
    std::span<const TreeEdit> edits) {
    TreeTransaction staged(model);
    for (const auto& edit : edits) {
        if (!staged.Apply(edit)) {
            return std::nullopt;
        }
    }
    return staged.Finish();
}

}
