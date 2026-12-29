/**
 * @file list-model.cc
 * @brief Connect a virtual list to a row model and preserve its scroll anchor across edits.
 */

#include "list-view.h"
#include "list-grid.h"
#include "../../../renderer/paint-border-style.h"
#include "../../model/drag-drop.h"
#if !defined(XOS_UI_DISABLE_VIEW_LABEL)
#include "../basic/label.h"
#endif

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::UI {

namespace {
/**
 * @brief Non-interactive overlay showing the current row insertion boundary.
 */
class DropIndicator final : public Element {
    /**
     * @brief Decide whether the element itself participates in pointer hit testing.
     * @return True if the operation succeeds.
     */
    bool HitTestSelf() const noexcept override {
        return false;
    }
};
}

/**
 * @brief Model subscriptions and transient interaction state for recycled rows.
 */
struct ListView::DataBinding {
    /**
     * @brief Shared data retained while the list model needs it.
     */
    std::shared_ptr<DataModel> data_;

    /**
     * @brief Subscription to model updates while this list is bound.
     */
    Observation changes_;

    /**
     * @brief Shared group retained while the list model needs it.
     */
    std::shared_ptr<DragDrop> group_;

    /**
     * @brief Destination accepting drops on model rows.
     */
    Observation receiver_;

    /**
     * @brief Shared marker retained while the list model needs it.
     */
    std::shared_ptr<Element> marker_;

    /**
     * @brief Identity captured when the pointer was pressed.
     */
    std::optional<RowId> pressed_;

    /**
     * @brief Active row identity used for keyboard navigation.
     */
    std::optional<RowId> current_;

    /**
     * @brief Local position where the drag candidate was pressed.
     */
    SkPoint start_{};

    /**
     * @brief Whether the current pointer press can begin a row drag.
     */
    bool pending_ = false;

    /**
     * @brief Whether selection is deferred until pointer release.
     */
    bool pending_selection_ = false;

    /**
     * @brief Temporary feedback shown before committing a change.
     */
    std::optional<SkPoint> preview_;

    /**
     * @brief Timestamp of the most recent frame update.
     */
    std::optional<Window::Clock::time_point> last_tick_;

    /**
     * @brief Whether the built-in row presentation is active.
     */
    bool defaults_ = false;
};

/**
 * @brief Read the data model.
 * @return Shared data model, or null if unavailable.
 */
std::shared_ptr<DataModel> ListView::GetDataModel() const noexcept {
    return binding_ ? binding_->data_ : nullptr;
}

/**
 * @brief Locate a row using the current scroll offset and row heights.
 * @param point Position to test in the target coordinate space.
 * @return The matching position, or no value if unavailable.
 */
std::optional<std::size_t> ListView::RowAt(SkPoint point) const noexcept {
    if (const auto row = HitTestAccessibilityRow(point)) {
        return row->index_;
    }
    return {};
}

/**
 * @brief Return the view currently bound to the requested logical row.
 * @param index Zero-based position in the collection.
 * @return Realized row view, or null for a row outside the retained range.
 */
std::shared_ptr<Element> ListView::GetRealizedRow(std::size_t index) const noexcept {
    const auto found = rows_.find(index);
    return found == rows_.end() ? nullptr : found->second;
}

/**
 * @brief Detach observers and retire the active row source.
 */
void ListView::UnbindData() {
    binding_->changes_.Reset();
    SetDragDrop({});
    SetAccessibleRows({});
    binding_.reset();
}

/**
 * @brief Bind a stable-ID model. Default rows are labels. Custom rows may use the existing
 * factory pair.
 * @param data Data supplied by the caller.
 * @param create Create for data model.
 * @param bind Bind for data model.
 * @return True if the change to data model was accepted.
 */
bool ListView::SetDataModel(std::shared_ptr<DataModel> data, CreateRow create, BindRow bind) {
    if (!data) {
        return !create && !bind && SetItems(0, {}, {});
    }
    if (static_cast<bool>(create) != static_cast<bool>(bind) || weak_from_this().expired()) {
        return false;
    }
    if (binding_ && binding_->data_ == data && binding_->defaults_ && !create) {
        return true;
    }
    const auto weak = std::weak_ptr(std::static_pointer_cast<ListView>(shared_from_this()));
    auto       link = std::make_shared<DataBinding>();
    link->defaults_ = !create;
    link->data_     = data;
    link->current_  = data->Selection().Current();
    if (!create) {
#if defined(XOS_UI_DISABLE_VIEW_LABEL)
        return false;
#else
        create = [] {
            auto label = std::make_shared<Label>();
            label->SetTextEllipsis(true);
            label->SetFontSize(13);
            label->EditLayout(
                [](YGNodeRef node) { YGNodeStyleSetPadding(node, YGEdgeHorizontal, 12); });
            return label;
        };
        bind = [weak, data](Element& row, std::size_t index) {
            if (auto list = weak.lock()) {
                auto& label = static_cast<Label&>(row);
                list->StyleBoundRow(label);
                label.SetText(data->TextAt(index));
            }
        };
#endif
    }
    auto projection = std::make_shared<Model>(Model{
        data->Count(),
        std::move(create),
        [data, bind = std::move(bind)](Element& row, std::size_t index) {
            const auto id = data->IdAt(index);
            if (!id) {
                return;
            }
            if (data->IsHierarchical()) {
                row.SetEnabled(data->IsRowEnabled(*id));
            }
            row.SetVisualState(ElementState::SELECTED, data->Selection().Contains(*id));
            bind(row, index);
        },
        {}});
    link->changes_ =
        data->Observe([weak, token = std::weak_ptr(link)](const DataModel::Change& change) {
            if (auto list = weak.lock(); list && list->binding_ == token.lock() && list->binding_) {
                list->ApplyDataChange(change);
            }
        });
    SetModel(std::move(projection), link);
    if (binding_ != link) {
        return false;
    }
    SetAccessibleRows(
        [data](std::size_t index) { return data->TextAt(index); },
        [weak](std::size_t index) {
            if (auto list = weak.lock()) {
                list->ActivateItem(index);
            }
        },
        [data](std::size_t index) {
            if (!data->IsHierarchical()) {
                return true;
            }
            const auto id = data->IdAt(index);
            return id && data->IsRowEnabled(*id);
        });
    return true;
}

/**
 * @brief Synchronize a recycled row with its selection state.
 * @param row Zero-based row position.
 */
void ListView::StyleBoundRow(Element& row) const {
#if !defined(XOS_UI_DISABLE_VIEW_LABEL)
    static_cast<Label&>(row).SetTextColor(row_ink_);
    if (grid_) {
        row.SetAttribute("text-align", "center");
        row.SetBackground(grid_->background_);
        row.SetPhysicalBorder(1, grid_->border_);
        row.SetCornerRadius(grid_->radius_);
        row.SetStateStyle(ElementState::HOVER, {.background_ = row_hover_});
        row.SetStateStyle(
            ElementState::SELECTED,
            {.background_ = row_selection_, .border_color_ = grid_->accent_});
        return;
    }
#endif
    row.SetStateStyle(ElementState::HOVER, {.background_ = row_hover_});
    row.SetStateStyle(ElementState::SELECTED, {.background_ = row_selection_});
}

/**
 * @brief Rebind visible rows after their underlying data changes.
 */
void ListView::RefreshBoundRows() {
    if (!binding_->defaults_ || model_ != realized_model_) {
        return;
    }
    for (const auto& [index, row] : rows_) {
        StyleBoundRow(*row);
    }
}

/**
 * @brief Refresh selection feedback on realized rows.
 */
void ListView::UpdateRowSelection() {
    const auto  link      = binding_;
    const auto& selection = link->data_->Selection();
    for (const auto& [index, row] : rows_) {
        const auto id = link->data_->IdAt(index);
        row->SetVisualState(ElementState::SELECTED, id && selection.Contains(*id));
    }
    InvalidateAccessibilityTree();
    const auto current  = selection.Current();
    const auto previous = std::exchange(link->current_, current);
    if (HasEventSubscriber("selection-set-changed")) {
        EmitEvent("selection-set-changed", static_cast<double>(selection.Count()));
    }
    if (link == binding_ && previous != current && HasEventSubscriber("selection-changed")) {
        EmitEvent("selection-changed", current ? std::to_string(*current) : std::string{});
    }
}

/**
 * @brief Reconcile the realized range and selection with a model notification.
 * @param change Description of the committed model change.
 */
void ListView::ApplyDataChange(const DataModel::Change& change) {
    using Kind      = DataModel::Change::Kind;
    const auto link = binding_;
    if (change.kind_ != Kind::SELECTION) {
        link->pressed_.reset();
        if (link->group_ && link->group_->IsSource(*this)) {
            link->group_->Cancel();
        }
        if (binding_ != link) {
            return;
        }
    }
    if (reconciling_ || link->pending_) {
        link->pending_ = true;
        link->pending_selection_ |= change.selection_changed_;
        Invalidate();
        return;
    }
    if (change.kind_ == Kind::UPDATE) {
        RefreshItems(change.first_, change.count_);
    } else if (change.kind_ == Kind::MOVE) {
        ++accessibility_generation_;
        RefreshItems(change.first_, change.count_);
    } else if (change.kind_ != Kind::SELECTION) {
        const auto count    = link->data_->Count();
        auto       restored = offset_;
        const auto top =
            grid_ ? grid_->anchor_.value_or(
                        grid_->Range(offset_, GetBounds().height(), model_->count_).first)
                  : static_cast<std::size_t>(offset_ / row_height_);
        const auto restore = [&](std::size_t index) {
            if (grid_) {
                restored += grid_->Top(index) - grid_->Top(top);
                grid_->anchor_ = index;
            } else {
                restored += (static_cast<double>(index) - top) * row_height_;
            }
        };
        if (grid_) {
            grid_->anchor_.reset();
        }
        if (const auto id = change.PreviousId(top)) {
            if (const auto anchor = link->data_->IndexOf(*id)) {
                restore(*anchor);
            } else if (
                link->data_->IsHierarchical() && change.kind_ == Kind::ERASE && change.first_) {
                restore(change.first_ - 1);
            }
        }
        ReplaceUniformProjection(count, restored, std::min(count, change.first_));
        if (count <= change.first_) {
            InvalidateAccessibilityTree();
        }
        Invalidate();
    }
    if (binding_ == link && change.selection_changed_) {
        UpdateRowSelection();
    }
}

/**
 * @brief Resume model notifications after a deferred reconciliation.
 * @param timestamp Frame timestamp supplied by the host.
 * @return True if the operation succeeds.
 */
bool ListView::ResumeBinding(Window::Clock::time_point timestamp) {
    const auto link = binding_;
    if (!reconciling_ && std::exchange(link->pending_, false)) {
        const auto selection = std::exchange(link->pending_selection_, false);
        ReplaceUniformProjection(link->data_->Count(), offset_, 0);
        if (binding_ == link && selection) {
            UpdateRowSelection();
        }
    }
    if (binding_ != link || !link->preview_ || !link->group_ || !link->group_->IsActive()) {
        return false;
    }

    /*
     * Only ask for more display ticks while a pointer can scroll toward an edge.
     */
    const auto height   = GetBounds().height();
    const auto edge     = std::min(24.f, height * .2f);
    const auto y        = link->preview_->y();
    const auto distance = y < edge ? y - edge : std::max(0.f, y - height + edge);
    if (edge <= 0 || !distance || (distance < 0 ? offset_ <= 0 : offset_ >= GetScrollLimit())) {
        link->last_tick_.reset();
        return false;
    }
    const auto previous = std::exchange(link->last_tick_, timestamp);
    if (previous && timestamp > *previous) {
        const auto dt = std::min(.05, std::chrono::duration<double>(timestamp - *previous).count());
        ScrollTo(offset_ + dt * 500 * std::clamp(distance / edge, -1.f, 1.f));
        if (binding_ == link && link->preview_) {
            PreviewDrop(link->preview_);
        }
    }
    return binding_ == link && link->preview_.has_value();
}

/**
 * @brief Retire pending drag feedback and the active row transfer.
 */
void ListView::CancelRowDrag() {
    const auto group = binding_->group_;
    if (group && group->IsSource(*this)) {
        group->Cancel();
    }
}

/**
 * @brief Forward activation to the row identified by its model position.
 * @param index Zero-based position in the collection.
 */
void ListView::ActivateItem(std::size_t index) {
    const auto data = GetDataModel();
    const auto id   = data ? data->IdAt(index) : std::nullopt;
    if (!id || !IsEnabled()) {
        return;
    }
    if (!data->Selection().Contains(*id) && !data->Selection().Select(*id)) {
        return;
    }
    if (data == GetDataModel() && HasEventSubscriber("item-activated")) {
        EmitEvent("item-activated", std::to_string(*id));
    }
}

/**
 * @brief Route text editing commands from the native input system.
 * @param event Input or control event being dispatched.
 * @return True if the input was consumed.
 */
bool ListView::OnTextInput(const TextInputEvent& event) {
    const auto link = binding_;
    if (!link || !IsEnabled() || event.type_ != TextInputEvent::Type::COMMAND) {
        return false;
    }
    if (event.command_ == TextCommand::ESCAPE) {
        const auto pressed = std::exchange(link->pressed_, {});
        if (link->group_ && link->group_->IsSource(*this)) {
            return link->group_->Cancel();
        }
        return pressed.has_value();
    }
    const auto& data      = *link->data_;
    auto&       selection = link->data_->Selection();
    const auto  count     = data.Count();
    if (!count) {
        return false;
    }
    const auto  current = selection.Current();
    const auto  row     = current ? data.IndexOf(*current) : std::nullopt;
    std::size_t next    = 0;
    const auto  step    = grid_ ? grid_->columns_ : 1;
    bool forward = event.command_ == TextCommand::HOME || event.command_ == TextCommand::DOWN;
    switch (event.command_) {
    case TextCommand::LEFT:
    case TextCommand::RIGHT:
        if (!grid_) {
            return false;
        }
        forward = (event.command_ == TextCommand::RIGHT) != grid_->rtl_;
        if (row) {
            next = forward ? std::min(*row + 1, count - 1) : (*row ? *row - 1 : 0);
        }
        break;
    case TextCommand::UP:         next = row && *row >= step ? *row - step : row.value_or(0); break;
    case TextCommand::DOWN:       next = row ? std::min(*row + step, count - 1) : 0; break;
    case TextCommand::HOME:       break;
    case TextCommand::END:        next = count - 1; break;
    case TextCommand::SELECT_ALL: return multi_select_ && selection.SelectAll();
    case TextCommand::ENTER:
    case TextCommand::ACTIVATE:
        if (!row) {
            return false;
        }
        ActivateItem(*row);
        return true;
    default: return false;
    }
    return MoveSelectionTo(next, forward, event.extend_);
}

/**
 * @brief Move the current row and optionally extend the selected range.
 * @param next Replacement state.
 * @param forward True to search toward increasing indices.
 * @param extend Whether to retain the current selection anchor.
 * @return True if the operation succeeds.
 */
bool ListView::MoveSelectionTo(std::size_t next, bool forward, bool extend) {
    const auto link      = binding_;
    auto&      data      = *link->data_;
    auto&      selection = data.Selection();
    if (data.IsHierarchical()) {
        auto enabled = data.EnabledRow(next, forward);
        if (!enabled && !selection.Current()) {
            enabled = data.EnabledRow(next, !forward);
        }
        if (!enabled) {
            return false;
        }
        next = *enabled;
    }
    const auto id = *data.IdAt(next);
    if (multi_select_ && extend) {
        selection.Extend(id);
    } else {
        selection.Select(id);
    }
    if (binding_ != link) {
        return true;
    }
    if (const auto current = data.IndexOf(id)) {
        RevealIndex(*current);
    }
    return true;
}

/**
 * @brief Scroll the requested row into the visible range.
 * @param index Zero-based position in the collection.
 */
void ListView::RevealIndex(std::size_t index) {
    if (!model_ || index >= model_->count_) {
        return;
    }
    if (grid_ && (GetBounds().width() <= 0 || GetBounds().height() <= 0)) {
        ScrollToIndex(index);
        return;
    }
    const auto top      = GetRowTop(*model_, index);
    const auto bottom   = grid_ ? top + grid_->height_ : GetRowTop(*model_, index + 1);
    const auto viewport = static_cast<double>(GetBounds().height());
    if (top < offset_ || bottom - top >= viewport) {
        ScrollTo(top);
    } else if (bottom > offset_ + viewport) {
        ScrollTo(bottom - viewport);
    }
    if (grid_) {
        grid_->anchor_ = index;
    }
}

/**
 * @brief Find the insertion boundary for a row drop.
 * @param point Position to test in the target coordinate space.
 * @return Insertion boundary in display order.
 */
std::size_t ListView::InsertionIndex(SkPoint point) const noexcept {
    if (grid_) {
        return grid_->Insertion(point, offset_, model_->count_);
    }
    const auto y   = point.y();
    const auto gap = std::floor((offset_ + y) / row_height_ + .5);
    return static_cast<std::size_t>(std::clamp(gap, 0., static_cast<double>(model_->count_)));
}

/**
 * @brief Position the insertion marker without modifying the model.
 * @param point Position to test in the target coordinate space.
 */
void ListView::PreviewDrop(std::optional<SkPoint> point) {
    const auto link = binding_;
    if (!link) {
        return;
    }
    if (!point) {
        link->preview_.reset();
        link->last_tick_.reset();
        if (auto marker = std::exchange(link->marker_, {})) {
            RemoveChild(*marker);
        }
        return;
    }
    if (link->preview_ != point) {
        link->preview_ = point;
        Invalidate();
    }
    const auto  index = InsertionIndex(*point);
    const float top   = std::clamp(
        static_cast<float>(static_cast<double>(index) * row_height_ - offset_) - 1,
        0.f,
        std::max(0.f, GetBounds().height() - 2));
    if (!link->marker_) {
        auto marker = std::make_shared<DropIndicator>();
        marker->SetBackground(0xff3478f6);
        marker->SetZIndex(1);
        marker->EditLayout([](YGNodeRef node) {
            YGNodeStyleSetPositionType(node, YGPositionTypeAbsolute);
            YGNodeStyleSetPosition(node, YGEdgeLeft, 4);
            YGNodeStyleSetPosition(node, YGEdgeRight, 4);
            YGNodeStyleSetHeight(node, 2);
        });
        link->marker_ = marker;
        AddChild(marker);
    }
    if (grid_) {
        const bool after =
            index && (index == model_->count_ ||
                      (index % grid_->columns_ == 0 && point->y() < grid_->Top(index) - offset_));
        const auto cell = grid_->Cell(after ? index - 1 : index, offset_);
        const auto x    = after != grid_->rtl_ ? cell.right() + grid_->gap_x_ / 2
                                               : cell.left() - grid_->gap_x_ / 2;
        const auto left =
            std::clamp(static_cast<float>(x) - 1, 0.f, std::max(0.f, GetBounds().width() - 2));
        link->marker_->EditLayout([&](YGNodeRef node) {
            YGNodeStyleSetPosition(node, YGEdgeLeft, left);
            YGNodeStyleSetPosition(node, YGEdgeRight, YGUndefined);
            YGNodeStyleSetWidth(node, 2);
            YGNodeStyleSetHeight(node, cell.height());
            YGNodeStyleSetPosition(node, YGEdgeTop, cell.top());
        });
        return;
    }
    link->marker_->EditLayout(
        [top](YGNodeRef node) { YGNodeStyleSetPosition(node, YGEdgeTop, top); });
}

/**
 * @brief Update the drag drop.
 * @param group Group for drag drop.
 * @return True if the change to drag drop was accepted.
 */
bool ListView::SetDragDrop(std::shared_ptr<DragDrop> group) {
    const auto link = binding_;
    if (!link) {
        return !group;
    }
    if (link->group_ == group) {
        return true;
    }
    if (link->group_ && link->group_->IsSource(*this)) {
        link->group_->Cancel();
    }
    PreviewDrop({});
    link->receiver_.Reset();
    link->pressed_.reset();
    link->group_ = group;
    if (!group) {
        return true;
    }
    const auto weak   = std::weak_ptr(std::static_pointer_cast<ListView>(shared_from_this()));
    auto       accept = [weak](const std::any& value, SkPoint point) {
        const auto view = weak.lock();
        const auto row  = std::any_cast<DragDrop::Row>(&value);
        return view && row && row->model_ && row->model_ == view->GetDataModel() &&
               row->model_->Revision() == row->revision_ && row->model_->IndexOf(row->id_) &&
               SkRect::MakeWH(view->GetAccessibilityRowWidth(), view->GetBounds().height())
                   .contains(point.x(), point.y());
    };
    link->receiver_ = group->Register(
        *this,
        {accept,
         [weak](std::optional<SkPoint> point) {
             if (auto list = weak.lock()) {
                 list->PreviewDrop(point);
             }
         },
         [weak, accept](const std::any& value, SkPoint point) {
             const auto list = weak.lock();
             if (!list || !accept(value, point)) {
                 return false;
             }
             const auto& row     = std::any_cast<const DragDrop::Row&>(value);
             const auto  history = list->binding_->group_->GetHistory();
             return row.model_->Move(
                 *row.model_->IndexOf(row.id_), 1, list->InsertionIndex(point), history.get());
         }});
    return static_cast<bool>(link->receiver_);
}

/**
 * @brief Translate pointer input into row selection and activation.
 * @param event Input or control event being dispatched.
 * @return True if the event was handled.
 */
bool ListView::HandleRowPointer(const PointerEvent& event) {
    using Type          = PointerEvent::Type;
    const auto    link  = binding_;
    const auto    group = link->group_;
    const SkPoint point{event.x_, event.y_};
    if (event.type_ == Type::CANCEL) {
        const bool pressed = std::exchange(link->pressed_, {}).has_value();
        if (group && group->IsSource(*this) && !group->IsNative()) {
            group->Cancel();
        }
        return pressed;
    }
    if (!IsEnabled() || !point.isFinite() || event.button_ != PointerEvent::Button::PRIMARY) {
        return false;
    }
    if (event.type_ == Type::DOWN) {
        const auto row = RowAt(point);
        if (!row) {
            return false;
        }
        const auto id = link->data_->IdAt(*row);
        if (!id || (link->data_->IsHierarchical() && !link->data_->IsRowEnabled(*id))) {
            return false;
        }
        RequestFocus();
        if (binding_ != link) {
            return false;
        }
        link->start_    = point;
        link->pressed_  = id;
        auto& selection = link->data_->Selection();
        if (multi_select_ && event.extend_selection_) {
            selection.Extend(*id);
        } else if (multi_select_ && event.toggle_selection_) {
            selection.Toggle(*id);
        } else {
            selection.Select(*id);
        }
        return true;
    }
    if (!link->pressed_) {
        return false;
    }
    if (event.type_ == Type::MOVE && group) {
        if (!group->IsActive() && SkPoint::Distance(point, link->start_) >= 4) {
            group->Begin(
                *this,
                link->start_,
                DragDrop::Row{link->data_, *link->pressed_, link->data_->Revision()});
        }
        if (group->IsSource(*this)) {
            group->Update(point);
        }
        return true;
    }
    if (event.type_ == Type::UP) {
        link->pressed_.reset();
        if (group && group->IsSource(*this)) {
            group->Drop(point);
        }
        return true;
    }
    return false;
}

/**
 * @brief Read the paint border.
 * @return The current paint border.
 */
Detail::PaintBorderStyle ListView::GetPaintBorder() const noexcept {
    auto border = ElementGroup::GetPaintBorder();

    /*
     * Keep the keyboard cue on the viewport, independent of row recycling
     * and of selections shared with a second list.
     */
    if (binding_ && GetStates().Has(ElementState::FOCUS) && !HasPointerFocus() &&
        HasActiveWindow()) {
        if (border.width_ <= 0) {
            border.width_    = 1;
            border.physical_ = true;
        }
        border.color_ = grid_ ? grid_->accent_ : GetWindowAppearance().accent_;
    }
    return border;
}

/**
 * @brief Update keyboard interaction and appearance after a focus change.
 * @param focused Whether the element has keyboard focus.
 */
void ListView::OnFocusChanged(bool focused) {
    InvalidateAppearance();
    if (focused || !binding_) {
        return;
    }
    binding_->pressed_.reset();
    const auto group = binding_->group_;
    if (group && group->IsSource(*this) && !group->IsNative()) {
        group->Cancel();
    }
}
}
