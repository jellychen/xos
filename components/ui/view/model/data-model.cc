#include "data-model.h"

#include "command-history.h"
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
#include "view/controller/container/tree-model.h"
#include "view/controller/container/tree-selection.h"
#endif
#include "common/functional/scope-exit.h"

#include <algorithm>
#include <numeric>
#include <utility>

namespace XOS::UI {

// Logical row offsets and IDs are independent. Flat orders are immutable runs.
// A hierarchy additionally tracks one disclosure while notifying observers.
struct DataModel::Order {
    struct Run {
        std::size_t offset_;
        RowId       first_, last_;

        bool operator==(const Run&) const noexcept = default;

        RowId Low() const noexcept {
            return std::min(first_, last_);
        }

        RowId High() const noexcept {
            return std::max(first_, last_);
        }

        std::size_t End() const noexcept {
            return offset_ + (High() - Low()) + 1;
        }

        RowId At(std::size_t index) const noexcept {
            const auto delta = index - offset_;
            return first_ <= last_ ? first_ + delta : first_ - delta;
        }
    };

    std::uint64_t            identity_ = 0;
    std::size_t              count_    = 0;
    std::vector<Run>         runs_;
    std::vector<std::size_t> by_id_;
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    struct Hierarchy {
        std::unique_ptr<Detail::TreeModel> model;
        Detail::TreeSelection              selected;
        // One empty projection can be reused. Detach it before storing it here
        // so that neither the tree nor a retained Change forms a reference cycle.
        std::shared_ptr<Order> spare;
    };

    std::shared_ptr<Hierarchy>                        tree;
    std::optional<Detail::TreeVisibility::Disclosure> disclosure;

    void Project(std::shared_ptr<Hierarchy> source) {
        tree   = std::move(source);
        count_ = tree->model->VisibleCount();
    }

    // Order is kept alive by a Change only if a subscriber retained a copy.
    // Ordinary notifications seek directly in the tree, including erased rows.
    // Only a retained Change needs an independent mapping for future edits.
    void Freeze() {
        count_ = 0;
        tree->model->PreviousSpans(*disclosure, 0, [this](std::size_t first, std::size_t end) {
            Append(first, end - 1);
            return true;
        });
        disclosure.reset();
    }
#endif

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

    void Append(std::span<const RowId> ids) {
        for (auto id : ids) {
            Append(id, id);
        }
    }

    std::size_t FindRun(std::size_t index) const noexcept {
        return std::lower_bound(
                   runs_.begin(),
                   runs_.end(),
                   index,
                   [](const Run& run, std::size_t row) { return run.End() <= row; }) -
               runs_.begin();
    }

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

    // A permutation of whole runs preserves ID order. Translate the old sorted
    // index in one linear pass. A split or a merge needs a fresh index.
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

    std::optional<RowId> At(std::size_t row) const noexcept {
        if (row >= count_) {
            return {};
        }
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
        if (tree) {
            std::uint32_t i;
            if (!runs_.empty()) {
                i = static_cast<std::uint32_t>(runs_[FindRun(row)].At(row));
            } else if (disclosure) {
                i = Detail::TreeModel::no_node_;
                tree->model->PreviousSpans(*disclosure, row, [&i](std::size_t start, std::size_t) {
                    i = static_cast<std::uint32_t>(start);
                    return false;
                });
                if (i == Detail::TreeModel::no_node_) {
                    return {};
                }
            } else {
                i = tree->model->Select(row);
            }
            return tree->model->Get(i).id_;
        }
#endif
        return runs_[FindRun(row)].At(row);
    }

    std::optional<std::size_t> Find(RowId id) const noexcept {
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
        if (tree) {
            const auto index = tree->model->Find(id);
            if (index == Detail::TreeModel::no_node_) {
                return {};
            }
            return tree->model->Rank(index);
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

DataModel::DataModel(ReadText text)
    : order_(std::make_shared<Order>()), text_(std::move(text)), selection_(*this) {
}

DataModel::DataModel(ReadText text, WriteCells write) : DataModel(std::move(text)) {
    write_ = std::move(write);
}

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

std::size_t DataModel::Count() const noexcept {
    return order_->count_;
}

std::optional<RowId> DataModel::IdAt(std::size_t index) const noexcept {
    return order_->At(index);
}

std::optional<std::size_t> DataModel::IndexOf(RowId id) const noexcept {
    return order_->Find(id);
}

std::optional<RowId> DataModel::Change::PreviousId(std::size_t index) const noexcept {
    return previous_->At(index);
}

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

Observation DataModel::Observe(std::function<void(const Change&)> changed) {
    return changed_.Add(std::move(changed));
}

bool DataModel::CanEdit() const noexcept {
    return !readers_ && !changed_.IsNotifying();
}

void DataModel::Publish(Change change) {
    const auto keep = weak_from_this().lock();
    if (change.kind_ != Change::Kind::SELECTION) {
        ++revision_;
        ++serial_;
    }
    changed_.Notify(change);
}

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

bool DataModel::IsHierarchical() const noexcept {
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    return bool(order_->tree);
#else
    return false;
#endif
}

bool DataModel::IsRowEnabled(RowId id) const noexcept {
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (const auto& tree = order_->tree) {
        const auto i = tree->model->Find(id);
        return i != Detail::TreeModel::no_node_ && tree->model->Rank(i, true).has_value();
    }
#endif
    return IndexOf(id).has_value();
}

std::optional<std::size_t> DataModel::EnabledRow(std::size_t row, bool forward) const noexcept {
    if (row >= Count()) {
        return {};
    }
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (const auto& tree = order_->tree) {
        const auto& model = *tree->model;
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
bool SelectionModel::TreeChange(
    bool                 changed,
    std::optional<RowId> current,
    std::optional<RowId> anchor) {
    if (!changed && current_ == current && anchor_ == anchor) {
        return true;
    }
    count_   = owner_.order_->tree->selected.Count();
    current_ = current;
    anchor_  = anchor;
    owner_.Publish({DataModel::Change::Kind::SELECTION, 0, 0, true, owner_.order_});
    return true;
}

bool DataModel::SetNodes(std::span<const TreeNode> nodes) {
    if (!CanEdit() || nodes.size() > MaxRows) {
        return false;
    }
    auto tree   = std::make_shared<Order::Hierarchy>();
    tree->model = Detail::TreeModel::Create(nodes);
    if (!tree->model) {
        return false;
    }
    auto next = std::make_shared<Order>();
    next->Project(tree);
    auto& selected = selection_;
    if (selected.Count()) {
        if (const auto& old = order_->tree) {
            tree->selected = old->selected;
            tree->selected.Remap(*old->model, *tree->model);
        } else {
            // Converting a flat data source visits the new snapshot rather
            // than enumerating a potentially much larger prior selection.
            std::vector<std::uint32_t> positions;
            for (std::uint32_t i = 0; i < nodes.size(); i = tree->model->NextVisible(i)) {
                if (nodes[i].enabled_ && selected.Contains(nodes[i].id_)) {
                    positions.push_back(i);
                }
            }
            tree->selected.SetPoints(positions);
        }
    }
    selected.selected_.clear();
    const auto previous = std::exchange(order_, std::move(next));
    const auto before   = selected.count_;
    selected.count_     = tree->selected.Count();
    if (selected.current_ && !selected.Contains(*selected.current_)) {
        auto first        = tree->selected.First(*tree->model);
        selected.current_ = first ? std::optional(tree->model->Get(*first).id_) : std::nullopt;
    }
    if (selected.anchor_ && !selected.Contains(*selected.anchor_)) {
        selected.anchor_ = selected.current_;
    }
    Publish({Change::Kind::RESET, 0, Count(), before != selected.count_, previous});
    return true;
}

bool DataModel::ApplyNodes(const Request& request, std::span<const TreeNode> nodes) {
    return request.serial_ == serial_ && request.order_.lock() == order_ && SetNodes(nodes);
}

std::size_t DataModel::GetNodeCount() const noexcept {
    return order_->tree ? order_->tree->model->Size() : 0;
}

std::optional<TreeNode> DataModel::GetNode(RowId id) const noexcept {
    if (!order_->tree) {
        return {};
    }
    const auto& model = *order_->tree->model;
    const auto  index = model.Find(id);
    if (index == Detail::TreeModel::no_node_) {
        return {};
    }
    auto node        = model.Get(index);
    node.expandable_ = model.CanExpand(index);
    return node;
}

std::optional<RowId> DataModel::ParentId(RowId id) const noexcept {
    if (!order_->tree) {
        return {};
    }
    const auto& model = *order_->tree->model;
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

bool DataModel::HasNextSibling(RowId id) const noexcept {
    if (!order_->tree) {
        return false;
    }
    const auto& model = *order_->tree->model;
    const auto  index = model.Find(id);
    if (index == Detail::TreeModel::no_node_) {
        return false;
    }
    const auto next = model.End(index);
    return next < model.Size() && model.Get(next).depth_ == model.Get(index).depth_;
}

bool DataModel::CanExpand(RowId id) const noexcept {
    const auto node = GetNode(id);
    return node && node->expandable_;
}

bool DataModel::SetExpanded(RowId id, bool expanded) {
    return ChangeDisclosure(id, expanded, false);
}

bool DataModel::RevealNode(RowId id) {
    return ChangeDisclosure(id, true, true);
}

bool DataModel::ChangeDisclosure(RowId id, bool expanded, bool reveal) {
    if (!CanEdit() || !order_->tree) {
        return false;
    }
    auto  tree  = order_->tree;
    auto& model = *tree->model;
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
            // A selection made across a collapsed branch must not grow on expansion.
            tree->selected.Remove(model, branch + 1, model.End(branch));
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
        tree->selected.Remove(model, index + 1, model.End(index));
        model.SetExpanded(index, expanded);
    }
    if (current && !selection.Contains(*current)) {
        if (auto other = tree->selected.First(model)) {
            selection.current_ = model.Get(*other).id_;
        } else if (!expanded && rank) {
            tree->selected.SetRange(model, index, index + 1);
            selection.current_ = id;
        } else {
            selection.current_ = {};
        }
    }
    if (selection.anchor_ && !selection.Contains(*selection.anchor_)) {
        selection.anchor_ = selection.current_;
    }
    selection.count_   = tree->selected.Count();
    const bool changed = count != selection.Count() || current != selection.current_;
    const auto old = Count(), now = model.VisibleCount();
    if (old == now) {
        Publish({Change::Kind::UPDATE, first, rank ? 1u : 0u, changed, order_});
        return true;
    }
    auto next = std::move(tree->spare);
    if (!next) {
        next = std::make_shared<Order>();
    }
    next->Project(tree);
    const auto previous  = std::exchange(order_, std::move(next));
    previous->disclosure = Detail::TreeVisibility::Disclosure{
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
        previous->tree.reset();
        previous->disclosure.reset();
        tree->spare = previous;
    }
    return true;
}
#endif

bool DataModel::ResetRange(std::size_t count, RowId first) {
    if (IsHierarchical() || !CanEdit() || count > MaxRows ||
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

bool DataModel::Reset(std::span<const RowId> ids) {
    if (IsHierarchical() || !CanEdit() || ids.size() > MaxRows) {
        return false;
    }
    auto next = std::make_shared<Order>();
    next->Append(ids);
    return next->Index() && Commit(std::move(next), Change::Kind::RESET, 0, ids.size());
}

bool DataModel::Insert(std::size_t before, std::span<const RowId> ids) {
    if (IsHierarchical() || !CanEdit() || before > Count() || ids.size() > MaxRows - Count()) {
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

    // Store inverse edits, never an entire index per undo entry. Identity is
    // restored on undo but not reused by unrelated changes or asynchronous work.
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

bool DataModel::Refresh(std::size_t first, std::size_t count) {
    if (!CanEdit() || first > Count() || count > Count() - first) {
        return false;
    }
    if (count) {
        Publish({Change::Kind::UPDATE, first, count, false, order_});
    }
    return true;
}

DataModel::Request DataModel::BeginRequest() noexcept {
    Request request;
    request.order_  = order_;
    request.serial_ = ++serial_;
    return request;
}

bool DataModel::Apply(const Request& request, std::span<const RowId> ids, ReadText text) {
    if (IsHierarchical() || !CanEdit() || request.serial_ != serial_ ||
        request.order_.lock() != order_ || ids.size() > MaxRows) {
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

// A tree with consecutive IDs can exchange whole intervals with this model,
// even after a reorder. Sparse domains still use per-ID validation.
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

bool SelectionModel::Contains(RowId id) const noexcept {
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (const auto& tree = owner_.order_->tree) {
        const auto i = tree->model->Find(id);
        return i != Detail::TreeModel::no_node_ && tree->selected.Contains(i) &&
               tree->model->Rank(i, true).has_value();
    }
#endif
    const auto it = std::lower_bound(
        selected_.begin(), selected_.end(), id, [](Interval interval, RowId value) {
            return interval.high_ < value;
        });
    return it != selected_.end() && it->low_ <= id;
}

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
    if (const auto& tree = owner_.order_->tree) {
        tree->selected.Visit(
            *tree->model, [&](std::uint32_t i) { return visit(tree->model->Get(i).id_); });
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

bool SelectionModel::Clear() {
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (const auto& tree = owner_.order_->tree) {
        if (!owner_.CanEdit()) {
            return false;
        }
        return TreeChange(tree->selected.SetPoints({}), {}, {});
    }
#endif
    return Replace({}, {}, {});
}

bool SelectionModel::Select(RowId id) {
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (const auto& tree = owner_.order_->tree) {
        if (!owner_.CanEdit()) {
            return false;
        }
        const auto i = tree->model->Find(id);
        if (i == Detail::TreeModel::no_node_ || !tree->model->Rank(i, true)) {
            return false;
        }
        return TreeChange(tree->selected.SetRange(*tree->model, i, i + 1), id, id);
    }
#endif
    return owner_.IndexOf(id) && Replace(
                                     {
                                         {id, id}
    },
                                     id,
                                     id);
}

bool SelectionModel::Set(std::span<const RowId> ids) {
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (const auto& tree = owner_.order_->tree) {
        if (!owner_.CanEdit()) {
            return false;
        }
        if (ids.empty()) {
            return Clear();
        }
        std::vector<std::uint32_t> positions;
        positions.reserve(ids.size());
        for (auto id : ids) {
            const auto i = tree->model->Find(id);
            if (i == Detail::TreeModel::no_node_ || !tree->model->Rank(i, true)) {
                return false;
            }
            positions.push_back(i);
        }
        std::ranges::sort(positions);
        positions.erase(std::unique(positions.begin(), positions.end()), positions.end());
        return TreeChange(tree->selected.SetPoints(positions), ids.back(), ids.front());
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

bool SelectionModel::SelectRange(RowId first, RowId last) {
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (const auto& tree = owner_.order_->tree) {
        if (!owner_.CanEdit()) {
            return false;
        }
        const auto a = tree->model->Find(first), b = tree->model->Find(last);
        if (a == Detail::TreeModel::no_node_ || b == Detail::TreeModel::no_node_ ||
            !tree->model->Rank(a, true) || !tree->model->Rank(b, true)) {
            return false;
        }
        return TreeChange(
            tree->selected.SetRange(*tree->model, std::min(a, b), std::max(a, b) + 1), last, first);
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

bool SelectionModel::Extend(RowId id) {
    return anchor_ ? SelectRange(*anchor_, id) : Select(id);
}

bool SelectionModel::SelectAll() {
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (const auto& tree = owner_.order_->tree) {
        if (!owner_.CanEdit()) {
            return false;
        }
        const auto& model = *tree->model;
        const auto  count = model.VisibleCount(true);
        if (!count) {
            return Clear();
        }
        const auto a = model.Select(0, true), b = model.Select(count - 1, true);
        return TreeChange(
            tree->selected.SetRange(model, a, b + 1), model.Get(b).id_, model.Get(a).id_);
    }
#endif
    if (!owner_.Count()) {
        return Clear();
    }
    return SelectRange(*owner_.IdAt(0), *owner_.IdAt(owner_.Count() - 1));
}

bool SelectionModel::Toggle(RowId id) {
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (const auto& tree = owner_.order_->tree) {
        if (!owner_.CanEdit()) {
            return false;
        }
        const auto& model = *tree->model;
        const auto  i     = model.Find(id);
        if (i == Detail::TreeModel::no_node_ || !model.Rank(i, true)) {
            return false;
        }
        tree->selected.Toggle(model, i);
        auto current = current_;
        if (tree->selected.Contains(i)) {
            current = id;
        } else if (current == id) {
            const auto first = tree->selected.First(model);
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
