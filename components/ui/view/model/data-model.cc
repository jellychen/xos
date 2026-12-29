/**
 * @file data-model.cc
 * @brief Track stable row identities, selection and changes to provider-backed data.
 */

#include "data-model.h"
#include "row-run.h"

#include "command-history.h"
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
#include "../controller/container/tree-model.h"
#include "../controller/container/tree-selection.h"
#endif
#include "common/functional/scope-exit.h"

#include <algorithm>
#include <numeric>
#include <utility>

namespace XOS::UI {

/**
 * @brief Logical row offsets and IDs are independent. Flat orders are immutable runs.
 * A hierarchy additionally tracks one disclosure while notifying observers.
 */
class DataModel::Order {
public:

    using Run = Detail::RowRun;

    /**
     * @brief Identity used by the data model.
     */
    std::uint64_t identity_ = 0;

    /**
     * @brief Number of rows represented by the order or affected range.
     */
    std::size_t count_ = 0;

    /**
     * @brief Consecutive identity ranges in display order.
     */
    std::vector<Run> runs_;

    /**
     * @brief Lookup from stable identities to runs independent of their display sequence.
     */
    std::vector<std::size_t> by_id_;
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    /**
     * @brief Tree projection and selection state owned by a hierarchical model.
     */
    struct Hierarchy {
        /**
         * @brief Model supplying the current row identities and content.
         */
        std::unique_ptr<Detail::TreeModel> model_;

        /**
         * @brief Selected nodes in the hierarchical projection.
         */
        Detail::TreeSelection selected_;

        /**
         * @brief One empty projection can be reused. Detach it before storing it here
         * so that neither the tree nor a retained Change forms a reference cycle.
         */
        std::shared_ptr<Order> spare_;
    };

    /**
     * @brief Optional hierarchical projection for tree-backed rows.
     */
    std::shared_ptr<Hierarchy> tree_;

    /**
     * @brief Expansion state controlling the visible hierarchy.
     */
    std::optional<Detail::TreeVisibility::Disclosure> disclosure_;

    /**
     * @brief Map the current data order to the displayed row sequence.
     * @param source Source of the operation.
     */
    void Project(std::shared_ptr<Hierarchy> source) {
        tree_  = std::move(source);
        count_ = tree_->model_->VisibleCount();
    }

    /**
     * @brief Order is kept alive by a Change only if a subscriber retained a copy.
     * Ordinary notifications seek directly in the tree, including erased rows.
     * Only a retained Change needs an independent mapping for future edits.
     */
    void Freeze() {
        count_ = 0;
        tree_->model_->PreviousSpans(*disclosure_, 0, [this](std::size_t first, std::size_t end) {
            Append(first, end - 1);
            return true;
        });
        disclosure_.reset();
    }
#endif

    /**
     * @brief Extend the display order by a run of row identities.
     * @param first First row identity, inclusive.
     * @param last Last row identity, inclusive.
     */
    void Append(RowId first, RowId last) {
        const auto count = std::max(first, last) - std::min(first, last) + 1;
        if (!runs_.empty()) {
            auto&      tail    = runs_.back();
            const bool forward = tail.first_ <= tail.last_ && first <= last && first > tail.last_ &&
                                 first - tail.last_ == 1;
            const bool backward = tail.first_ >= tail.last_ && first >= last &&
                                  tail.last_ > first && tail.last_ - first == 1;
            if (forward || backward) {
                tail.last_ = last;
                count_ += count;
                return;
            }
        }
        runs_.push_back({count_, first, last});
        count_ += count;
    }

    /**
     * @brief Extend the display order by a run of row identities.
     * @param ids Stable row identities in the supplied order.
     */
    void Append(std::span<const RowId> ids) {
        for (auto id : ids) {
            Append(id, id);
        }
    }

    /**
     * @brief Locate the contiguous row run containing the requested position.
     * @param index Zero-based position in the collection.
     * @return Index of the run containing the requested position.
     */
    std::size_t FindRun(std::size_t index) const noexcept {
        return std::lower_bound(
                   runs_.begin(),
                   runs_.end(),
                   index,
                   [](const Run& run, std::size_t row) { return run.End() <= row; }) -
               runs_.begin();
    }

    /**
     * @brief Extract a contiguous range of the row order.
     * @param src Src.
     * @param first First entry in the range.
     * @param end End.
     */
    void Slice(const Order& src, std::size_t first, std::size_t end) {
        if (first >= end) {
            return;
        }
        for (auto i = src.FindRun(first); i < src.runs_.size(); ++i) {
            const auto& run = src.runs_[i];
            if (run.offset_ >= end) {
                break;
            }
            Append(run.At(std::max(run.offset_, first)), run.At(std::min(run.End(), end) - 1));
        }
    }

    /**
     * @brief Resolve the position within the indexed row runs.
     * @return True if the operation succeeds.
     */
    bool Index() {
        by_id_.resize(runs_.size());
        std::iota(by_id_.begin(), by_id_.end(), std::size_t{});
        std::sort(by_id_.begin(), by_id_.end(), [&](auto a, auto b) {
            return runs_[a].Low() < runs_[b].Low();
        });
        for (std::size_t i = 1; i < by_id_.size(); ++i) {
            if (runs_[by_id_[i - 1]].High() >= runs_[by_id_[i]].Low()) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief A permutation of whole runs preserves ID order. Translate the old sorted
     * index in one linear pass. A split or a merge needs a fresh index.
     * @param old Old.
     * @param start Start.
     * @param middle Middle.
     * @param finish Finish.
     * @return True if the operation succeeds.
     */
    bool IndexMove(const Order& old, std::size_t start, std::size_t middle, std::size_t finish) {
        if (runs_.size() != old.runs_.size()) {
            return Index();
        }
        const auto a = old.FindRun(start);
        const auto b = old.FindRun(middle);
        const auto c = old.FindRun(finish);
        if (old.runs_[a].offset_ != start || old.runs_[b].offset_ != middle ||
            (c < old.runs_.size() && old.runs_[c].offset_ != finish)) {
            return Index();
        }
        by_id_.reserve(runs_.size());
        for (auto ordinal : old.by_id_) {
            if (ordinal >= a && ordinal < c) {
                ordinal = ordinal < b ? ordinal + (c - b) : ordinal - (b - a);
            }
            by_id_.push_back(ordinal);
        }
        return true;
    }

    /**
     * @brief Resolve the row identity at the requested offset.
     * @param row Zero-based row position.
     * @return Directory entry at the requested position.
     */
    std::optional<RowId> At(std::size_t row) const noexcept {
        if (row >= count_) {
            return {};
        }
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
        if (tree_) {
            std::uint32_t i;
            if (!runs_.empty()) {
                i = static_cast<std::uint32_t>(runs_[FindRun(row)].At(row));
            } else if (disclosure_) {
                i = Detail::TreeModel::no_node_;
                tree_->model_->PreviousSpans(
                    *disclosure_, row, [&i](std::size_t start, std::size_t) {
                        i = static_cast<std::uint32_t>(start);
                        return false;
                    });
                if (i == Detail::TreeModel::no_node_) {
                    return {};
                }
            } else {
                i = tree_->model_->Select(row);
            }
            return tree_->model_->Get(i).id_;
        }
#endif
        return runs_[FindRun(row)].At(row);
    }

    /**
     * @brief Locate the display index of a stable row identity.
     * @param id Stable row identity, independent of display order.
     * @return Matching implementation, or null if unavailable.
     */
    std::optional<std::size_t> Find(RowId id) const noexcept {
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
        if (tree_) {
            const auto index = tree_->model_->Find(id);
            if (index == Detail::TreeModel::no_node_) {
                return {};
            }
            return tree_->model_->Rank(index);
        }
#endif
        const auto it =
            std::lower_bound(by_id_.begin(), by_id_.end(), id, [&](std::size_t index, RowId value) {
                return runs_[index].High() < value;
            });
        if (it == by_id_.end()) {
            return {};
        }
        const auto& run = runs_[*it];
        if (id < run.Low()) {
            return {};
        }
        return run.offset_ + (run.first_ <= run.last_ ? id - run.first_ : run.first_ - id);
    }
};

/**
 * @brief Initialize the data model with the supplied text.
 * @param text Text supplied by the caller.
 */
DataModel::DataModel(ReadText text)
    : order_(std::make_shared<Order>()), text_(std::move(text)), selection_(*this) {
}

/**
 * @brief Initialize the data model.
 * @param text Text supplied by the caller.
 * @param write Write.
 */
DataModel::DataModel(ReadText text, WriteCells write) : DataModel(std::move(text)) {
    write_ = std::move(write);
}

/**
 * @brief Validate and submit one batch of cell changes to the provider.
 * @param cells Cells.
 * @param error Receives diagnostic text on failure.
 * @return True if the request was accepted, including a valid no-op.
 */
bool DataModel::EditCells(std::span<const CellEdit> cells, std::string& error) {
    error.clear();
    if (!write_ || !CanEdit() || cells.empty()) {
        error = !write_ ? "Read-only model" : cells.empty() ? "No cells to edit" : "Model is busy";
        return false;
    }
    auto        first = Count();
    std::size_t last  = 0;
    for (const auto& cell : cells) {
        const auto row = IndexOf(cell.id_);
        if (!row) {
            error = "Unknown row ID " + std::to_string(cell.id_);
            return false;
        }
        if (IsHierarchical() && !IsRowEnabled(cell.id_)) {
            error = "Disabled row " + std::to_string(cell.id_);
            return false;
        }
        first = std::min(first, *row);
        last  = std::max(last, *row);
    }
    const auto keep = weak_from_this().lock();
    {
        ++readers_;
        const Common::ScopeExit done([&]() noexcept { --readers_; });
        if (!write_(cells, error)) {
            if (error.empty()) {
                error = "Edit rejected";
            }
            return false;
        }
    }
    return Refresh(first, last - first + 1);
}

/**
 * @brief Count the rows in the current projection.
 * @return Number of entries in the current collection.
 */
std::size_t DataModel::Count() const noexcept {
    return order_->count_;
}

/**
 * @brief Resolve a logical row position to its stable identity.
 * @param index Zero-based position in the collection.
 * @return Stable identity, or no value for an out-of-range position.
 */
std::optional<RowId> DataModel::IdAt(std::size_t index) const noexcept {
    return order_->At(index);
}

/**
 * @brief Locate the current position of a stable row identity.
 * @param id Stable row identity, independent of display order.
 * @return Display position, or no value if the identity is absent.
 */
std::optional<std::size_t> DataModel::IndexOf(RowId id) const noexcept {
    return order_->Find(id);
}

/**
 * @brief Look up a viewport anchor using the order before this edit.
 * @param index Zero-based position in the collection.
 * @return The matching row identity, or no value if unavailable.
 */
std::optional<RowId> DataModel::Change::PreviousId(std::size_t index) const noexcept {
    return previous_->At(index);
}

/**
 * @brief Ask the provider for display text at a logical row and column.
 * @param index Zero-based position in the collection.
 * @param column Zero-based column position.
 * @return Cell text supplied by the data provider.
 */
std::string DataModel::TextAt(std::size_t index, std::size_t column) const {
    const auto id = IdAt(index);
    if (!id) {
        return {};
    }
    if (!text_) {
        return column ? std::string{} : std::to_string(*id);
    }
    const auto keep = weak_from_this().lock();
    ++readers_;
    const Common::ScopeExit done([&]() noexcept { --readers_; });
    return text_(*id, column);
}

/**
 * @brief Register a callback until the returned observation is released.
 * @param changed Whether the previous state changed.
 * @return A token that keeps the subscription active until released.
 */
Observation DataModel::Observe(std::function<void(const Change&)> changed) {
    return changed_.Add(std::move(changed));
}

/**
 * @brief Check whether the data model can edit.
 * @return True when the model can accept changes.
 */
bool DataModel::CanEdit() const noexcept {
    return !readers_ && !changed_.IsNotifying();
}

/**
 * @brief Notify listeners of a committed model change.
 * @param change Description of the committed model change.
 */
void DataModel::Publish(Change change) {
    const auto keep = weak_from_this().lock();
    if (change.kind_ != Change::Kind::SELECTION) {
        ++revision_;
        ++serial_;
    }
    changed_.Notify(change);
}

/**
 * @brief Publish a validated row order and its change description.
 * @param next Replacement state.
 * @param kind Kind.
 * @param first First entry in the range.
 * @param count Number of entries in the range.
 * @param force Whether to bypass the unchanged-state check.
 * @return True if the request was accepted, including a valid no-op.
 */
bool DataModel::Commit(
    std::shared_ptr<Order> next,
    Change::Kind           kind,
    std::size_t            first,
    std::size_t            count,
    bool                   force) {
    if (!CanEdit()) {
        return false;
    }
    if (!force && next->runs_ == order_->runs_) {
        return true;
    }
    if (!next->identity_) {
        next->identity_ = ++next_identity_;
    }
    auto       previous = std::exchange(order_, std::move(next));
    const bool changed =
        (kind == Change::Kind::RESET || kind == Change::Kind::ERASE) && selection_.RetainExisting();
    Publish({kind, first, count, changed, std::move(previous)});
    return true;
}

/**
 * @brief A hierarchy projects enabled selections and exposes visible rows to all bound views.
 * @return True when the data model is hierarchical.
 */
bool DataModel::IsHierarchical() const noexcept {
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    return bool(order_->tree_);
#else
    return false;
#endif
}

/**
 * @brief Check whether the data model is row enabled.
 * @param id Stable row identity, independent of display order.
 * @return True when the data model is row enabled.
 */
bool DataModel::IsRowEnabled(RowId id) const noexcept {
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (const auto& tree = order_->tree_) {
        const auto i = tree->model_->Find(id);
        return i != Detail::TreeModel::no_node_ && tree->model_->Rank(i, true).has_value();
    }
#endif
    return IndexOf(id).has_value();
}

/**
 * @brief Return an interactive visible row at or beyond the requested position.
 * @param row Zero-based row position.
 * @param forward True to search toward increasing indices.
 * @return The matching position, or no value if unavailable.
 */
std::optional<std::size_t> DataModel::EnabledRow(std::size_t row, bool forward) const noexcept {
    if (row >= Count()) {
        return {};
    }
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (const auto& tree = order_->tree_) {
        const auto& model = *tree->model_;
        const auto  i     = model.Select(row);
        if (model.Get(i).enabled_) {
            return row;
        }
        auto rank = model.CountEnabledBefore(i);
        if (forward ? rank >= model.VisibleCount(true) : !rank) {
            return {};
        }
        return model.Rank(model.Select(forward ? rank : rank - 1, true));
    }
#endif
    return row;
}

#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
/**
 * @brief Reconcile the current row and range anchor with a hierarchy update.
 * @param changed Whether the previous state changed.
 * @param current Current item identity, if available.
 * @param anchor Origin used when extending the selection.
 * @return True if the request was accepted, including a valid no-op.
 */
bool SelectionModel::TreeChange(
    bool                 changed,
    std::optional<RowId> current,
    std::optional<RowId> anchor) {
    if (!changed && current_ == current && anchor_ == anchor) {
        return true;
    }
    count_   = owner_.order_->tree_->selected_.Count();
    current_ = current;
    anchor_  = anchor;
    owner_.Publish({DataModel::Change::Kind::SELECTION, 0, 0, true, owner_.order_});
    return true;
}

/**
 * @brief Update the nodes.
 * @param nodes Nodes in traversal order.
 * @return True if the request was accepted, including a valid no-op.
 */
bool DataModel::SetNodes(std::span<const TreeNode> nodes) {
    if (!CanEdit() || nodes.size() > max_rows_) {
        return false;
    }
    auto tree    = std::make_shared<Order::Hierarchy>();
    tree->model_ = Detail::TreeModel::Create(nodes);
    if (!tree->model_) {
        return false;
    }
    auto next = std::make_shared<Order>();
    next->Project(tree);
    auto& selected = selection_;
    if (selected.Count()) {
        if (const auto& old = order_->tree_) {
            tree->selected_ = old->selected_;
            tree->selected_.Remap(*old->model_, *tree->model_);
        } else {
            /*
             * Converting a flat data source visits the new snapshot rather
             * than enumerating a potentially much larger prior selection.
             */
            std::vector<std::uint32_t> positions;
            for (std::uint32_t i = 0; i < nodes.size(); i = tree->model_->NextVisible(i)) {
                if (nodes[i].enabled_ && selected.Contains(nodes[i].id_)) {
                    positions.push_back(i);
                }
            }
            tree->selected_.SetPoints(positions);
        }
    }
    selected.selected_.clear();
    const auto previous = std::exchange(order_, std::move(next));
    const auto before   = selected.count_;
    selected.count_     = tree->selected_.Count();
    if (selected.current_ && !selected.Contains(*selected.current_)) {
        auto first        = tree->selected_.First(*tree->model_);
        selected.current_ = first ? std::optional(tree->model_->Get(*first).id_) : std::nullopt;
    }
    if (selected.anchor_ && !selected.Contains(*selected.anchor_)) {
        selected.anchor_ = selected.current_;
    }
    Publish({Change::Kind::RESET, 0, Count(), before != selected.count_, previous});
    return true;
}

/**
 * @brief Install the node snapshot only while the request remains current.
 * @param request Request identifying the pending operation.
 * @param nodes Nodes in traversal order.
 * @return True if the request was accepted, including a valid no-op.
 */
bool DataModel::ApplyNodes(const Request& request, std::span<const TreeNode> nodes) {
    return request.serial_ == serial_ && request.order_.lock() == order_ && SetNodes(nodes);
}

/**
 * @brief Count hierarchy entries including descendants hidden by collapsed ancestors.
 * @return The current node count.
 */
std::size_t DataModel::GetNodeCount() const noexcept {
    return order_->tree_ ? order_->tree_->model_->Size() : 0;
}

/**
 * @brief Read the node.
 * @param id Stable row identity, independent of display order.
 * @return The matching value, or no value if unavailable.
 */
std::optional<TreeNode> DataModel::GetNode(RowId id) const noexcept {
    if (!order_->tree_) {
        return {};
    }
    const auto& model = *order_->tree_->model_;
    const auto  index = model.Find(id);
    if (index == Detail::TreeModel::no_node_) {
        return {};
    }
    auto node        = model.Get(index);
    node.expandable_ = model.CanExpand(index);
    return node;
}

/**
 * @brief Find the immediate parent of a hierarchy entry.
 * @param id Stable row identity, independent of display order.
 * @return The matching row identity, or no value if unavailable.
 */
std::optional<RowId> DataModel::ParentId(RowId id) const noexcept {
    if (!order_->tree_) {
        return {};
    }
    const auto& model = *order_->tree_->model_;
    const auto  index = model.Find(id);
    if (index == Detail::TreeModel::no_node_) {
        return {};
    }
    const auto parent = model.Parent(index);
    if (parent == Detail::TreeModel::no_node_) {
        return {};
    }
    return model.Get(parent).id_;
}

/**
 * @brief Check whether another node follows at the same level.
 * @param id Stable row identity, independent of display order.
 * @return True when another node follows at the same level.
 */
bool DataModel::HasNextSibling(RowId id) const noexcept {
    if (!order_->tree_) {
        return false;
    }
    const auto& model = *order_->tree_->model_;
    const auto  index = model.Find(id);
    if (index == Detail::TreeModel::no_node_) {
        return false;
    }
    const auto next = model.End(index);
    return next < model.Size() && model.Get(next).depth_ == model.Get(index).depth_;
}

/**
 * @brief Determine whether the node exposes child rows.
 * @param id Stable row identity, independent of display order.
 * @return True when the node exposes child rows.
 */
bool DataModel::CanExpand(RowId id) const noexcept {
    const auto node = GetNode(id);
    return node && node->expandable_;
}

/**
 * @brief Update the expanded.
 * @param id Stable row identity, independent of display order.
 * @param expanded Expanded for expanded.
 * @return True if the request was accepted, including a valid no-op.
 */
bool DataModel::SetExpanded(RowId id, bool expanded) {
    return ChangeDisclosure(id, expanded, false);
}

/**
 * @brief Expand the ancestors needed to expose the requested node.
 * @param id Stable row identity, independent of display order.
 * @return True if the request was accepted, including a valid no-op.
 */
bool DataModel::RevealNode(RowId id) {
    return ChangeDisclosure(id, true, true);
}

/**
 * @brief Update the projection and publish the affected visible range.
 * @param id Stable row identity, independent of display order.
 * @param expanded Expanded.
 * @param reveal Reveal.
 * @return True if the request was accepted, including a valid no-op.
 */
bool DataModel::ChangeDisclosure(RowId id, bool expanded, bool reveal) {
    if (!CanEdit() || !order_->tree_) {
        return false;
    }
    auto  tree  = order_->tree_;
    auto& model = *tree->model_;
    auto  index = model.Find(id);
    if (index == Detail::TreeModel::no_node_) {
        return false;
    }
    const auto  rank        = model.Rank(index);
    auto&       selection   = selection_;
    const auto  current     = selection.current_;
    const auto  count       = selection.Count();
    std::size_t first       = rank.value_or(0);
    auto        branchIndex = index;
    if (reveal) {
        if (rank) {
            return true;
        }
        const auto exposed = model.Reveal(index, [&](std::uint32_t branch) {
            branchIndex = branch;

            /*
             * A selection made across a collapsed branch must not grow on expansion.
             */
            tree->selected_.Remove(model, branch + 1, model.End(branch));
        });
        if (!exposed) {
            return false;
        }
        first = *exposed;
    } else {
        if (!model.CanExpand(index) || !model.Get(index).enabled_) {
            return false;
        }
        if (model.Get(index).expanded_ == expanded) {
            return true;
        }
        tree->selected_.Remove(model, index + 1, model.End(index));
        model.SetExpanded(index, expanded);
    }
    if (current && !selection.Contains(*current)) {
        if (auto other = tree->selected_.First(model)) {
            selection.current_ = model.Get(*other).id_;
        } else if (!expanded && rank) {
            tree->selected_.SetRange(model, index, index + 1);
            selection.current_ = id;
        } else {
            selection.current_ = {};
        }
    }
    if (selection.anchor_ && !selection.Contains(*selection.anchor_)) {
        selection.anchor_ = selection.current_;
    }
    selection.count_   = tree->selected_.Count();
    const bool changed = count != selection.Count() || current != selection.current_;
    const auto old = Count(), now = model.VisibleCount();
    if (old == now) {
        Publish({Change::Kind::UPDATE, first, rank ? 1u : 0u, changed, order_});
        return true;
    }
    auto next = std::move(tree->spare_);
    if (!next) {
        next = std::make_shared<Order>();
    }
    next->Project(tree);
    const auto previous   = std::exchange(order_, std::move(next));
    previous->disclosure_ = Detail::TreeVisibility::Disclosure{
        branchIndex + 1, model.End(branchIndex), now > old ? 1 : -1};
    Publish(
        {now > old ? Change::Kind::INSERT : Change::Kind::ERASE,
         first + 1,
         now > old ? now - old : old - now,
         changed,
         previous});
    if (previous.use_count() > 1) {
        previous->Freeze();
    } else {
        previous->tree_.reset();
        previous->disclosure_.reset();
        tree->spare_ = previous;
    }
    return true;
}
#endif

/**
 * @brief Replace row order with a contiguous sequence of identities.
 * @param count Number of entries in the range.
 * @param first First row identity, inclusive.
 * @return True if the request was accepted, including a valid no-op.
 */
bool DataModel::ResetRange(std::size_t count, RowId first) {
    if (IsHierarchical() || !CanEdit() || count > max_rows_ ||
        (count && count - 1 > std::numeric_limits<RowId>::max() - first)) {
        return false;
    }
    if (count == Count() &&
        (!count || (order_->runs_.size() == 1 && order_->runs_.front().first_ == first &&
                    order_->runs_.front().last_ >= first))) {
        return true;
    }
    auto next = std::make_shared<Order>();
    if (count) {
        next->Append(first, first + (count - 1));
    }
    return next->Index() && Commit(std::move(next), Change::Kind::RESET, 0, count);
}

/**
 * @brief Replace the projected row order with the supplied identities.
 * @param ids Stable row identities in the supplied order.
 * @return True if the request was accepted, including a valid no-op.
 */
bool DataModel::Reset(std::span<const RowId> ids) {
    if (IsHierarchical() || !CanEdit() || ids.size() > max_rows_) {
        return false;
    }
    auto next = std::make_shared<Order>();
    next->Append(ids);
    return next->Index() && Commit(std::move(next), Change::Kind::RESET, 0, ids.size());
}

/**
 * @brief Insert stable row identities at a display boundary.
 * @param before Insertion boundary in the current order.
 * @param ids Stable row identities in the supplied order.
 * @return True if the request was accepted, including a valid no-op.
 */
bool DataModel::Insert(std::size_t before, std::span<const RowId> ids) {
    if (IsHierarchical() || !CanEdit() || before > Count() || ids.size() > max_rows_ - Count()) {
        return false;
    }
    if (ids.empty()) {
        return true;
    }
    auto next = std::make_shared<Order>();
    next->Slice(*order_, 0, before);
    next->Append(ids);
    next->Slice(*order_, before, Count());
    return next->Index() && Commit(std::move(next), Change::Kind::INSERT, before, ids.size());
}

/**
 * @brief Remove a contiguous span of rows from the model.
 * @param first First entry in the range.
 * @param count Number of entries in the range.
 * @return True if the request was accepted, including a valid no-op.
 */
bool DataModel::Erase(std::size_t first, std::size_t count) {
    if (IsHierarchical() || !CanEdit() || first > Count() || count > Count() - first) {
        return false;
    }
    if (!count) {
        return true;
    }
    auto next = std::make_shared<Order>();
    next->Slice(*order_, 0, first);
    next->Slice(*order_, first + count, Count());
    return next->Index() && Commit(std::move(next), Change::Kind::ERASE, first, count);
}

/**
 * @brief 'before' is a gap in the original order. Count() appends.
 * @param first First entry in the range.
 * @param count Number of entries in the range.
 * @param before Insertion boundary in the current order.
 * @param history Command history for undo and redo.
 * @return True if the request was accepted, including a valid no-op.
 */
bool DataModel::Move(
    std::size_t     first,
    std::size_t     count,
    std::size_t     before,
    CommandHistory* history) {
    if (IsHierarchical() || !CanEdit() || first > Count() || count > Count() - first ||
        before > Count()) {
        return false;
    }
    const auto end = first + count;
    if (!count || (first <= before && before <= end)) {
        return true;
    }
    const auto identity = ++next_identity_;
    if (!history) {
        return MoveRows(first, count, before, identity);
    }

    /*
     * Store inverse edits, never an entire index per undo entry. Identity is
     * restored on undo but not reused by unrelated changes or asynchronous work.
     */
    const auto operation =
        [weak = weak_from_this(), count](
            std::size_t row, std::size_t gap, std::uint64_t from, std::uint64_t to) {
            return [weak, row, count, gap, from, to] {
                const auto owner = weak.lock();
                return owner && !owner->IsHierarchical() && owner->CanEdit() &&
                       owner->order_->identity_ == from && owner->MoveRows(row, count, gap, to);
            };
        };
    const auto destination = before < first ? before : before - count;
    const auto restore     = before < first ? end : first;
    return history->Execute(
        "Move",
        operation(first, before, order_->identity_, identity),
        operation(destination, restore, identity, order_->identity_));
}

/**
 * @brief Move a contiguous range while preserving stable row identities.
 * @param first First entry in the range.
 * @param count Number of entries in the range.
 * @param before Insertion boundary in the current order.
 * @param identity Identity.
 * @return True if the request was accepted, including a valid no-op.
 */
bool DataModel::MoveRows(
    std::size_t   first,
    std::size_t   count,
    std::size_t   before,
    std::uint64_t identity) {
    const auto end    = first + count;
    const auto start  = std::min(first, before);
    const auto finish = std::max(end, before);
    auto       next   = std::make_shared<Order>();
    next->identity_   = identity;
    next->runs_.reserve(order_->runs_.size() + 3);
    next->Slice(*order_, 0, start);
    if (before < first) {
        next->Slice(*order_, first, end);
        next->Slice(*order_, before, first);
    } else {
        next->Slice(*order_, end, before);
        next->Slice(*order_, first, end);
    }
    next->Slice(*order_, finish, Count());
    if (!next->IndexMove(*order_, start, before < first ? first : end, finish)) {
        return false;
    }
    return Commit(std::move(next), Change::Kind::MOVE, start, finish - start);
}

/**
 * @brief Mark a row range for rebinding without replacing its identities.
 * @param first First entry in the range.
 * @param count Number of entries in the range.
 * @return True if the request was accepted, including a valid no-op.
 */
bool DataModel::Refresh(std::size_t first, std::size_t count) {
    if (!CanEdit() || first > Count() || count > Count() - first) {
        return false;
    }
    if (count) {
        Publish({Change::Kind::UPDATE, first, count, false, order_});
    }
    return true;
}

/**
 * @brief Capture the current data revision for a deferred provider response.
 * @return Token identifying the pending model response.
 */
DataModel::Request DataModel::BeginRequest() noexcept {
    Request request;
    request.order_  = order_;
    request.serial_ = ++serial_;
    return request;
}

/**
 * @brief Apply a response to the matching model request.
 * @param request Request identifying the pending operation.
 * @param ids Stable row identities in the supplied order.
 * @param text Text supplied by the caller.
 * @return True if the request was accepted, including a valid no-op.
 */
bool DataModel::Apply(const Request& request, std::span<const RowId> ids, ReadText text) {
    if (IsHierarchical() || !CanEdit() || request.serial_ != serial_ ||
        request.order_.lock() != order_ || ids.size() > max_rows_) {
        return false;
    }
    auto next = std::make_shared<Order>();
    next->Append(ids);
    if (!next->Index()) {
        return false;
    }
    if (text) {
        text_ = std::move(text);
    }
    return Commit(std::move(next), Change::Kind::RESET, 0, ids.size(), true);
}

/**
 * @brief Merge overlapping or adjacent intervals into ordered ranges.
 * @param ranges Intervals to merge in place.
 */
void SelectionModel::Normalize(Ranges& ranges) {
    if (ranges.size() < 2) {
        return;
    }
    std::sort(ranges.begin(), ranges.end(), [](auto a, auto b) { return a.low_ < b.low_; });
    std::size_t n = 0;
    for (const auto range : ranges) {
        if (n && (range.low_ <= ranges[n - 1].high_ || range.low_ - ranges[n - 1].high_ == 1)) {
            ranges[n - 1].high_ = std::max(ranges[n - 1].high_, range.high_);
        } else {
            ranges[n++] = range;
        }
    }
    ranges.resize(n);
}

/**
 * @brief A tree with consecutive IDs can exchange whole intervals with this model,
 * even after a reorder. Sparse domains still use per-ID validation.
 * @param first First row identity, inclusive.
 * @param last Last row identity, inclusive.
 * @return True if the intervals cover every identity in the range.
 */
bool SelectionModel::CoversDomain(RowId first, RowId last) const noexcept {
    if (owner_.IsHierarchical()) {
        return false;
    }
    const auto& order = *owner_.order_;
    if (!order.count_) {
        return false;
    }
    const auto low  = order.runs_[order.by_id_.front()].Low();
    const auto high = order.runs_[order.by_id_.back()].High();
    return high - low == order.count_ - 1 && low <= first && high >= last;
}

/**
 * @brief Check membership without expanding the selected intervals.
 * @param id Stable row identity, independent of display order.
 * @return True if the row belongs to a selected interval.
 */
bool SelectionModel::Contains(RowId id) const noexcept {
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (const auto& tree = owner_.order_->tree_) {
        const auto i = tree->model_->Find(id);
        return i != Detail::TreeModel::no_node_ && tree->selected_.Contains(i) &&
               tree->model_->Rank(i, true).has_value();
    }
#endif
    const auto it = std::lower_bound(
        selected_.begin(), selected_.end(), id, [](Interval interval, RowId value) {
            return interval.high_ < value;
        });
    return it != selected_.end() && it->low_ <= id;
}

/**
 * @brief Visit selected rows in display order. Returning false stops enumeration.
 * @param visit Visitor returning false to stop enumeration.
 * @return True when enumeration completed without an early stop.
 */
bool SelectionModel::Visit(const std::function<bool(RowId)>& visit) const {
    if (!visit) {
        return false;
    }
    if (!count_) {
        return true;
    }
    const auto keep = owner_.weak_from_this().lock();
    ++owner_.readers_;
    const Common::ScopeExit done([&]() noexcept { --owner_.readers_; });
    if (count_ == 1) {
        visit(*current_);
        return true;
    }
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (const auto& tree = owner_.order_->tree_) {
        tree->selected_.Visit(
            *tree->model_, [&](std::uint32_t i) { return visit(tree->model_->Get(i).id_); });
        return true;
    }
#endif
    if (count_ <= 16 && owner_.order_->runs_.size() > 128) {
        Common::SmallVector<std::size_t, 16> rows;
        for (const auto range : selected_) {
            for (RowId id = range.low_;; ++id) {
                rows.push_back(*owner_.IndexOf(id));
                if (id == range.high_) {
                    break;
                }
            }
        }
        std::sort(rows.begin(), rows.end());
        for (auto row : rows) {
            if (!visit(*owner_.IdAt(row))) {
                break;
            }
        }
        return true;
    }
    for (const auto& run : owner_.order_->runs_) {
        const auto begin = std::lower_bound(
            selected_.begin(), selected_.end(), run.Low(), [](Interval a, RowId low) {
                return a.high_ < low;
            });
        const auto end =
            std::upper_bound(begin, selected_.end(), run.High(), [](RowId high, Interval a) {
                return high < a.low_;
            });
        const bool reversed = run.first_ > run.last_;
        for (auto i = begin; i != end; ++i) {
            const auto& interval = reversed ? *(end - 1 - (i - begin)) : *i;
            const auto  low      = std::max(interval.low_, run.Low());
            const auto  high     = std::min(interval.high_, run.High());
            for (auto id = reversed ? high : low;;) {
                if (!visit(id)) {
                    return true;
                }
                if (id == (reversed ? low : high)) {
                    break;
                }
                if (reversed) {
                    --id;
                } else {
                    ++id;
                }
            }
        }
    }
    return true;
}

/**
 * @brief Publish new selection intervals and navigation state.
 * @param next Replacement state.
 * @param current Current item identity, if available.
 * @param anchor Origin used when extending the selection.
 * @return True if the request was accepted, including a valid no-op.
 */
bool SelectionModel::Replace(
    Ranges               next,
    std::optional<RowId> current,
    std::optional<RowId> anchor) {
    if (!owner_.CanEdit()) {
        return false;
    }
    Normalize(next);
    if (selected_ == next && current_ == current && anchor_ == anchor) {
        return true;
    }
    selected_ = std::move(next);
    count_    = 0;
    for (auto range : selected_) {
        count_ += range.high_ - range.low_ + 1;
    }
    current_ = current;
    anchor_  = anchor;
    owner_.Publish({DataModel::Change::Kind::SELECTION, 0, 0, true, owner_.order_});
    return true;
}

/**
 * @brief Remove all selected rows and reset range navigation.
 * @return True if the request was accepted, including a valid no-op.
 */
bool SelectionModel::Clear() {
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (const auto& tree = owner_.order_->tree_) {
        if (!owner_.CanEdit()) {
            return false;
        }
        return TreeChange(tree->selected_.SetPoints({}), {}, {});
    }
#endif
    return Replace({}, {}, {});
}

/**
 * @brief Make one row the current selection.
 * @param id Stable row identity, independent of display order.
 * @return True if the request was accepted, including a valid no-op.
 */
bool SelectionModel::Select(RowId id) {
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (const auto& tree = owner_.order_->tree_) {
        if (!owner_.CanEdit()) {
            return false;
        }
        const auto i = tree->model_->Find(id);
        if (i == Detail::TreeModel::no_node_ || !tree->model_->Rank(i, true)) {
            return false;
        }
        return TreeChange(tree->selected_.SetRange(*tree->model_, i, i + 1), id, id);
    }
#endif
    return owner_.IndexOf(id) && Replace(
                                     {
                                         {id, id}
    },
                                     id,
                                     id);
}

/**
 * @brief Replace the selection with explicit row identities.
 * @param ids Stable row identities in the supplied order.
 * @return True if the request was accepted, including a valid no-op.
 */
bool SelectionModel::Set(std::span<const RowId> ids) {
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (const auto& tree = owner_.order_->tree_) {
        if (!owner_.CanEdit()) {
            return false;
        }
        if (ids.empty()) {
            return Clear();
        }
        std::vector<std::uint32_t> positions;
        positions.reserve(ids.size());
        for (auto id : ids) {
            const auto i = tree->model_->Find(id);
            if (i == Detail::TreeModel::no_node_ || !tree->model_->Rank(i, true)) {
                return false;
            }
            positions.push_back(i);
        }
        std::ranges::sort(positions);
        positions.erase(std::unique(positions.begin(), positions.end()), positions.end());
        return TreeChange(tree->selected_.SetPoints(positions), ids.back(), ids.front());
    }
#endif
    if (ids.empty()) {
        return Clear();
    }
    Ranges ranges;
    for (const auto id : ids) {
        if (!owner_.IndexOf(id)) {
            return false;
        }
        ranges.push_back({id, id});
    }
    return Replace(std::move(ranges), ids.back(), ids.front());
}

/**
 * @brief Select the inclusive range between two row identities.
 * @param first First row identity, inclusive.
 * @param last Last row identity, inclusive.
 * @return True if the request was accepted, including a valid no-op.
 */
bool SelectionModel::SelectRange(RowId first, RowId last) {
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (const auto& tree = owner_.order_->tree_) {
        if (!owner_.CanEdit()) {
            return false;
        }
        const auto a = tree->model_->Find(first), b = tree->model_->Find(last);
        if (a == Detail::TreeModel::no_node_ || b == Detail::TreeModel::no_node_ ||
            !tree->model_->Rank(a, true) || !tree->model_->Rank(b, true)) {
            return false;
        }
        return TreeChange(
            tree->selected_.SetRange(*tree->model_, std::min(a, b), std::max(a, b) + 1),
            last,
            first);
    }
#endif
    const auto a = owner_.IndexOf(first);
    const auto b = owner_.IndexOf(last);
    if (!a || !b) {
        return false;
    }
    const auto  start  = std::min(*a, *b);
    const auto  finish = std::max(*a, *b);
    Ranges      ranges;
    const auto& order = *owner_.order_;
    if (!start && finish + 1 == order.count_) {
        const auto low  = order.runs_[order.by_id_.front()].Low();
        const auto high = order.runs_[order.by_id_.back()].High();
        if (high - low == order.count_ - 1) {
            return Replace(
                {
                    {low, high}
            },
                last,
                first);
        }
    }
    for (auto i = order.FindRun(start); i < order.runs_.size(); ++i) {
        const auto& run = order.runs_[i];
        if (run.offset_ > finish) {
            break;
        }
        const auto x = run.At(std::max(run.offset_, start));
        const auto y = run.At(std::min(run.End() - 1, finish));
        ranges.push_back({std::min(x, y), std::max(x, y)});
    }
    return Replace(std::move(ranges), last, first);
}

/**
 * @brief Extend the selection from the current anchor to a row.
 * @param id Stable row identity, independent of display order.
 * @return True if the request was accepted, including a valid no-op.
 */
bool SelectionModel::Extend(RowId id) {
    return anchor_ ? SelectRange(*anchor_, id) : Select(id);
}

/**
 * @brief Include the complete row domain in the selection.
 * @return True if the request was accepted, including a valid no-op.
 */
bool SelectionModel::SelectAll() {
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (const auto& tree = owner_.order_->tree_) {
        if (!owner_.CanEdit()) {
            return false;
        }
        const auto& model = *tree->model_;
        const auto  count = model.VisibleCount(true);
        if (!count) {
            return Clear();
        }
        const auto a = model.Select(0, true), b = model.Select(count - 1, true);
        return TreeChange(
            tree->selected_.SetRange(model, a, b + 1), model.Get(b).id_, model.Get(a).id_);
    }
#endif
    if (!owner_.Count()) {
        return Clear();
    }
    return SelectRange(*owner_.IdAt(0), *owner_.IdAt(owner_.Count() - 1));
}

/**
 * @brief Invert membership of a single row.
 * @param id Stable row identity, independent of display order.
 * @return True if the request was accepted, including a valid no-op.
 */
bool SelectionModel::Toggle(RowId id) {
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (const auto& tree = owner_.order_->tree_) {
        if (!owner_.CanEdit()) {
            return false;
        }
        const auto& model = *tree->model_;
        const auto  i     = model.Find(id);
        if (i == Detail::TreeModel::no_node_ || !model.Rank(i, true)) {
            return false;
        }
        tree->selected_.Toggle(model, i);
        auto current = current_;
        if (tree->selected_.Contains(i)) {
            current = id;
        } else if (current == id) {
            const auto first = tree->selected_.First(model);
            current          = first ? std::optional(model.Get(*first).id_) : std::nullopt;
        }
        return TreeChange(true, current, current);
    }
#endif
    if (!owner_.IndexOf(id)) {
        return false;
    }
    if (!Contains(id)) {
        Ranges next = selected_;
        next.push_back({id, id});
        return Replace(std::move(next), id, id);
    }
    Ranges next;
    for (const auto interval : selected_) {
        if (id < interval.low_ || id > interval.high_) {
            next.push_back(interval);
        } else {
            if (interval.low_ < id) {
                next.push_back({interval.low_, id - 1});
            }
            if (id < interval.high_) {
                next.push_back({id + 1, interval.high_});
            }
        }
    }
    if (next.empty()) {
        return Clear();
    }
    const auto current = current_ == id ? next.front().low_ : *current_;
    return Replace(std::move(next), current, current);
}

/**
 * @brief Discard selection entries that no longer belong to the model.
 * @return True if the request was accepted, including a valid no-op.
 */
bool SelectionModel::RetainExisting() {
    if (selected_.empty()) {
        return false;
    }
    if (count_ == 1) {
        if (owner_.IndexOf(*current_)) {
            return false;
        }
        selected_.clear();
        current_ = anchor_ = {};
        count_             = 0;
        return true;
    }
    const auto& order = *owner_.order_;
    Ranges      next;
    std::size_t index = 0;
    for (const auto interval : selected_) {
        while (index < order.by_id_.size()) {
            const auto& run = order.runs_[order.by_id_[index]];
            if (interval.high_ < run.Low()) {
                break;
            }
            if (interval.low_ <= run.High()) {
                next.push_back(
                    {std::max(interval.low_, run.Low()), std::min(interval.high_, run.High())});
            }
            if (interval.high_ <= run.High()) {
                break;
            }
            ++index;
        }
    }
    Normalize(next);
    if (selected_ == next) {
        return false;
    }
    selected_ = std::move(next);
    count_    = 0;
    for (const auto range : selected_) {
        count_ += range.high_ - range.low_ + 1;
    }
    if (!count_) {
        current_ = anchor_ = {};
    } else {
        if (!current_ || !Contains(*current_)) {
            current_ = selected_.front().low_;
        }
        if (!anchor_ || !Contains(*anchor_)) {
            anchor_ = current_;
        }
    }
    return true;
}

}
