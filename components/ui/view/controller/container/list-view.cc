/**
 * @file list-view.cc
 * @brief Reuses only the rows intersecting the viewport of a large list.
 */

#include "list-view.h"
#include "list-grid.h"

#include "../../attr/attributes.h"
#include "../basic/scroll-bar.h"
#include "common/functional/scope-exit.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Declarative property names.
 */
constexpr char kSmoothScrollingAttribute[] = "smooth-scrolling";
constexpr char kRowHeightAttribute[]       = "row-height";
constexpr char kScrollbarAttribute[]       = "scrollbar";

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kScrollbarPrefix[] = "scrollbar-";

/**
 * @brief Event names used to route actions through the view tree.
 */
constexpr char kScrollChangedEvent[] = "scroll-changed";

}

/**
 * @brief Withhold transient row views because an assistive client can retain old handles.
 * @return False for recycled descendants.
 */
bool ListView::ExposesAccessibleDescendants() const noexcept {
    return false;
}

namespace {

/**
 * @brief Largest model count accepted by either row source.
 */
constexpr auto kMaxRows = static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max());

/**
 * @brief Extra rows retained on each side of the visible range.
 */
constexpr std::size_t kOverscan = 2;

}

/**
 * @brief Set up the list viewport, overlay scrollbar and display-frame hook.
 */
ListView::ListView() : ElementGroup(true), scrollbar_(std::make_shared<ScrollBar>()) {
    scrollbar_->EditLayout([](YGNodeRef node) {
        YGNodeStyleSetPositionType(node, YGPositionTypeAbsolute);
        YGNodeStyleSetPosition(node, YGEdgeRight, 0);
        YGNodeStyleSetPosition(node, YGEdgeTop, 0);
        YGNodeStyleSetPosition(node, YGEdgeBottom, 0);
        YGNodeStyleSetWidth(node, scrollbar_gutter_width_);
    });
    scrollbar_->SetOnScroll([this](double offset) { ScrollTo(offset); });
    AddChild(scrollbar_);
}

/**
 * @brief Break the scrollbar callback's borrowed reference to the container.
 */
ListView::~ListView() {
    if (binding_) {
        CancelRowDrag();
    }
    scrollbar_->SetOnScroll({});
}

/**
 * @brief Update list metrics from the builder or application.
 * @param name Declarative property.
 * @param value Attribute token.
 * @return True when recognized and applied.
 */
bool ListView::SetAttribute(std::string_view name, std::string_view value) {
    if (name == "multi-select") {
        const auto flag = Detail::ParseBoolean(value);
        if (!flag) {
            return false;
        }
        SetMultiSelect(*flag);
        return true;
    }
    if (name == "row-text-color" || name == "row-hover-color" || name == "row-selection-color") {
        const auto color = Detail::ParseColor(value);
        if (!color) {
            return false;
        }
        auto& slot = name == "row-text-color"    ? row_ink_
                     : name == "row-hover-color" ? row_hover_
                                                 : row_selection_;
        if (std::exchange(slot, *color) != *color && binding_) {
            RefreshBoundRows();
        }
        return true;
    }
    if (name == kSmoothScrollingAttribute) {
        if (const auto enabled = Detail::ParseBoolean(value)) {
            SetSmoothScrolling(*enabled);
            return true;
        }
        return false;
    }
    if (name == kRowHeightAttribute) {
        const auto height = Detail::ParseNumber(value);
        return height && SetRowHeight(*height);
    }
    if (name == kScrollbarAttribute) {
        if (auto enabled = Detail::ParseBoolean(value)) {
            if (show_scrollbar_ == *enabled) {
                return true;
            }
            show_scrollbar_ = *enabled;
            ReconcileRows();
            Invalidate();
            return true;
        }
        return false;
    }
    if (name == "scrollbar-gutter") {
        if (value != "stable" && value != "auto") {
            return false;
        }
        if (stable_scrollbar_gutter_ == (value == "stable")) {
            return true;
        }
        stable_scrollbar_gutter_ = value == "stable";
        ReconcileRows();
        Invalidate();
        return true;
    }
    if (name.starts_with(kScrollbarPrefix)) {
        return scrollbar_->SetAttribute(name.substr(10), value);
    }
    return ElementGroup::SetAttribute(name, value);
}

/**
 * @brief Update uniform-height list geometry and reconcile the viewport.
 * @param height Finite logical row height between 1 and 32767 inclusive.
 * @return True when the height is within range.
 */
bool ListView::SetRowHeight(float height) {
    if (!std::isfinite(height) || height < 1 || height > 32767) {
        return false;
    }
    if (row_height_ == height) {
        return true;
    }
    row_height_ = height;
    ReconcileRows();
    Invalidate();
    return true;
}

/**
 * @brief Update the model without allocating storage proportional to its size.
 * @param count Logical row count.
 * @param create Factory for reusable views.
 * @param bind Callback applying each row's model data.
 * @return True if the callbacks and count are valid.
 */
bool ListView::SetItems(std::size_t count, CreateRow create, BindRow bind) {
    if (count > kMaxRows || (count && (!create || !bind))) {
        return false;
    }
    SetModel(
        count ? std::make_shared<Model>(Model{count, std::move(create), std::move(bind), {}})
              : nullptr);
    return true;
}

/**
 * @brief Reconcile a fixed-height model after rows are appended or evicted.
 * @param count New total row count.
 * @param dropped Number of previously published rows removed from the front.
 * @param binding Whether surviving views need another bind.
 * @return True once the count has been accepted.
 */
bool ListView::SetUniformItemCount(
    std::size_t        count,
    std::size_t        dropped,
    RetainedRowBinding binding) {
    if (binding_ || !model_ || model_ != realized_model_ || !model_->heights_.IsEmpty() ||
        dropped > model_->count_ || count > kMaxRows || reconciling_) {
        return false;
    }
    if (count != model_->count_ || dropped != 0) {
        if (count < model_->count_ || dropped != 0) {
            ++accessibility_generation_;
        }
        if (dropped != 0) {
            const auto top =
                grid_ ? grid_->Range(offset_, GetBounds().height(), model_->count_).first : 0;
            const auto displacement =
                grid_ ? grid_->Top(top) - grid_->Top(top > dropped ? top - dropped : 0)
                      : static_cast<double>(dropped) * row_height_;
            if (grid_) {
                grid_->anchor_.reset();
                laid_out_row_height_ = 0;
            }
            requested_offset_ = std::max(0.0, offset_ - displacement);
            scroll_motion_.Translate(requested_offset_ - offset_);
            ShiftRealizedRows(dropped);
        }
        const auto firstShifted = rows_.empty() ? count : rows_.begin()->first;
        const auto endShifted = rows_.empty() ? count : std::min(count, rows_.rbegin()->first + 1);
        model_->count_        = count;
        const auto model      = model_;
        ReconcileRows();
        if (binding == RetainedRowBinding::REBIND && model == model_ && dropped != 0 &&
            firstShifted < endShifted) {
            /*
             * These views survived the shift, so their binder receives their new index.
             */
            RefreshItems(firstShifted, endShifted - firstShifted);
        } else if (describe_accessible_row_) {
            InvalidateAccessibilityTree();
        }
        Invalidate();
    }
    return true;
}

/**
 * @brief Apply the tree's new projection and refresh its intersecting realized rows.
 * @param count Positive visible count from the same model.
 * @param offset Viewport position after resolving its logical anchor.
 * @param firstChanged First row with changed presentation or meaning.
 */
void ListView::ReplaceUniformProjection(
    std::size_t count,
    double      offset,
    std::size_t firstChanged) {
    ++accessibility_generation_;
    model_->count_ = count;
    scroll_motion_.Translate(offset - offset_);
    requested_offset_ = offset;
    ReconcileRows();
    static_cast<void>(RefreshItems(firstChanged, count - firstChanged));
}

/**
 * @brief Index variable-height rows in one pass without constructing their views.
 * @param heights Known logical height for each row.
 * @param create Factory for detached reusable rows.
 * @param bind Callback applying data for a visible index.
 * @return True when a new model was installed.
 */
bool ListView::SetSizedItems(std::span<const float> heights, CreateRow create, BindRow bind) {
    if (grid_) {
        return false;
    }
    if (heights.empty()) {
        return SetItems(0, {}, {});
    }
    if (heights.size() > kMaxRows || !create || !bind) {
        return false;
    }
    Detail::ListRowHeights indexed;
    if (!indexed.Assign(heights)) {
        return false;
    }
    SetModel(
        std::make_shared<Model>(
            Model{heights.size(), std::move(create), std::move(bind), std::move(indexed)}));
    return true;
}

/**
 * @brief Install a model that learns the height of each row when Yoga lays out its content.
 * @param count Logical model size.
 * @param estimate Initial logical height of an unmeasured row.
 * @param create Factory for reusable views.
 * @param bind Callback applying each absolute row's content.
 * @return True when the estimate and callbacks are valid.
 */
bool ListView::SetMeasuredItems(std::size_t count, float estimate, CreateRow create, BindRow bind) {
    if (grid_) {
        return false;
    }
    if (count == 0) {
        return SetItems(0, {}, {});
    }
    if (count > kMaxRows || !create || !bind) {
        return false;
    }
    Detail::ListRowHeights geometry;
    if (!geometry.AssignEstimated(count, estimate)) {
        return false;
    }
    SetModel(
        std::make_shared<Model>(
            Model{count, std::move(create), std::move(bind), std::move(geometry)}));
    return true;
}

/**
 * @brief Commit a new data source and request its initial realization.
 * @param model New data source, or null when empty.
 * @param binding Binding for model.
 */
void ListView::SetModel(std::shared_ptr<Model> model, std::shared_ptr<DataBinding> binding) {
    if (grid_) {
        grid_->anchor_.reset();
        grid_->pending_index_.reset();
    }
    if (binding_) {
        UnbindData();
    }
    binding_ = std::move(binding);
    scroll_motion_.Cancel();
    ++accessibility_generation_;
    model_ = std::move(model);
    if (describe_accessible_row_) {
        InvalidateAccessibilityTree();
    }
    ReconcileRows();
    Invalidate();
}

/**
 * @brief Extend the cumulative geometry without rebuilding retained rows.
 * @param height Logical height of the new final row.
 * @return True after the boundary is appended to the current sized model.
 */
bool ListView::AppendSizedItem(float height) {
    return UpdateSizedItems(std::span(&height, 1));
}

/**
 * @brief Publish an indexed tail batch and retire the specified leading rows.
 * @param heights Known logical row heights for the appended data.
 * @param dropped Number of old leading rows removed by the data source.
 * @param binding Whether surviving views need another bind.
 * @return True when the entire batch was committed.
 */
bool ListView::UpdateSizedItems(
    std::span<const float> heights,
    std::size_t            dropped,
    RetainedRowBinding     binding) {
    return UpdateIndexedItems(heights.size(), dropped, heights, binding);
}

/**
 * @brief Advance an intrinsic-height list using the estimate for newly appended rows.
 * @param appended Number of unmeasured tail rows.
 * @param dropped Number of old leading rows removed by the data source.
 * @param binding Whether surviving views need another bind.
 * @return True when the entire batch was committed.
 */
bool ListView::UpdateMeasuredItems(
    std::size_t        appended,
    std::size_t        dropped,
    RetainedRowBinding binding) {
    return UpdateIndexedItems(appended, dropped, std::nullopt, binding);
}

/**
 * @brief Apply one rolling geometry update and retain surviving visible records.
 * @param appended Number of new tail rows.
 * @param dropped Number of old rows removed from the front.
 * @param heights Known appended heights, or no value to use the shared estimate.
 * @param binding Whether surviving views need another bind.
 * @return True when the model and entire update were valid.
 */
bool ListView::UpdateIndexedItems(
    std::size_t                           appended,
    std::size_t                           dropped,
    std::optional<std::span<const float>> heights,
    RetainedRowBinding                    binding) {
    const auto model = model_;
    if (!model || model->heights_.IsEmpty() || dropped > model->count_ ||
        appended > kMaxRows - (model->count_ - dropped) ||
        (dropped != 0 && (reconciling_ || model != realized_model_))) {
        return false;
    }
    auto&      geometry = model->heights_;
    const auto anchor   = dropped != 0 ? geometry.Find(offset_, false) : 0;
    const auto oldTop   = dropped != 0 ? geometry.GetTop(anchor) : 0;
    if (!(heights ? geometry.Append(*heights) : geometry.AppendEstimated(appended))) {
        return false;
    }
    if (dropped == 0 && appended == 0) {
        return true;
    }
    model->count_ += appended;
    model->count_ -= dropped;
    if (dropped != 0) {
        ++accessibility_generation_;
        geometry.DropPrefix(dropped);
        geometry.UpdateEstimate();
        requested_offset_ = offset_;
        if (anchor >= dropped) {
            PreserveScrollAnchor(*model, anchor - dropped, oldTop);
        } else {
            requested_offset_ = 0;
            scroll_motion_.Translate(-offset_);
        }
        ShiftRealizedRows(dropped);
    }
    const auto firstShifted = rows_.empty() ? model->count_ : rows_.begin()->first;
    const auto endShifted   = rows_.empty() ? model->count_ : rows_.rbegin()->first + 1;
    ReconcileRows();
    if (binding == RetainedRowBinding::REBIND && dropped != 0 && model == model_ &&
        firstShifted < endShifted) {
        RefreshItems(firstShifted, endShifted - firstShifted);
    } else if (describe_accessible_row_) {
        InvalidateAccessibilityTree();
    }
    Invalidate();
    return true;
}

/**
 * @brief Apply an indexed height change and preserve the viewport when it was above the view.
 * @param index Absolute item index.
 * @param height New logical height.
 * @return True when the list accepted the height.
 */
bool ListView::SetItemHeight(std::size_t index, float height) {
    return SetItemHeights(index, std::span(&height, 1));
}

/**
 * @brief Update indexed heights as a batch and preserve the viewport's leading row position.
 * @param first First affected row.
 * @param heights Logical heights in model order.
 * @return True when the range and current model permit the update.
 */
bool ListView::SetItemHeights(std::size_t first, std::span<const float> heights) {
    if (!model_ || model_ != realized_model_ || reconciling_ || model_->heights_.IsEmpty()) {
        return false;
    }
    auto&      geometry = model_->heights_;
    const auto anchor   = geometry.Find(offset_, false);
    const auto oldTop   = geometry.GetTop(anchor);
    const auto changed  = geometry.SetRange(first, heights);
    if (!changed) {
        return false;
    }
    if (*changed == 0) {
        return true;
    }
    geometry.UpdateEstimate();
    PreserveScrollAnchor(*model_, anchor, oldTop);
    const auto end = first + heights.size();
    for (auto row = rows_.lower_bound(first); row != rows_.end() && row->first < end; ++row) {
        ApplyRowStyle(*row->second, *model_, row->first, reserved_scrollbar_);
    }
    ReconcileRows();
    Invalidate();
    return true;
}

/**
 * @brief Refresh a realized item's contents in place, preserving its absolute index.
 * @param index Logical row to update.
 * @return True after the refresh, or when the item is already offscreen.
 */
bool ListView::RefreshItem(std::size_t index) {
    return RefreshItems(index, 1);
}

/**
 * @brief Update the viewport's realized rows whose model entries changed.
 * @param first First changed absolute item index.
 * @param count Number of changed items.
 * @return True when the bounds are valid and row reconciliation is idle.
 */
bool ListView::RefreshItems(std::size_t first, std::size_t count) {
    if (!model_ || model_ != realized_model_ || first > model_->count_ ||
        count > model_->count_ - first || reconciling_) {
        return false;
    }
    if (count != 0 && describe_accessible_row_) {
        InvalidateAccessibilityTree();
    }
    const auto end   = first + count;
    auto       found = rows_.lower_bound(first);
    if (found == rows_.end() || found->first >= end) {
        return true;
    }
    const auto model = realized_model_;
    {
        reconciling_ = true;
        const XOS::Common::ScopeExit finish([&]() noexcept { reconciling_ = false; });
        while (found != rows_.end() && found->first < end && model == model_) {
            const auto index = found->first;
            const auto row   = found->second;
            model->bind_(*row, index);
            if (row_indices_.contains(row.get())) {
                ApplyRowStyle(*row, *model, index, reserved_scrollbar_);
                MarkChildPaintDirty(*row);
            }

            /*
             * A binder may remove this or another realized row.
             */
            found = rows_.upper_bound(index);
        }
    }
    if (reconcile_pending_) {
        ReconcileRows();
    }
    Invalidate();
    return true;
}

/**
 * @brief Scroll the logical model without touching offscreen row data.
 * @param offset Requested pixel offset.
 */
void ListView::ScrollTo(double offset) {
    scroll_motion_.Cancel();
    ApplyScrollOffset(offset);
}

/**
 * @brief Toggle smooth scrolling without changing the current offset.
 * @param enabled True to enable damping and honor native momentum.
 */
void ListView::SetSmoothScrolling(bool enabled) noexcept {
    scroll_motion_.SetEnabled(enabled);
}

/**
 * @brief Reconcile rows at the sampled or programmatic scroll offset.
 * @param offset Requested scroll offset in logical pixels.
 */
void ListView::ApplyScrollOffset(double offset) {
    if (!std::isfinite(offset)) {
        return;
    }
    if (grid_) {
        grid_->pending_index_.reset();
        grid_->anchor_.reset();
    }
    const auto requested = std::max(0.0, offset);
    if (requested == requested_offset_) {
        return;
    }
    requested_offset_   = requested;
    const auto previous = offset_;
    ReconcileRows();
    if (offset_ != previous) {
        Invalidate();
    }
}

/**
 * @brief Compute a row's logical position with double precision.
 * @param index Item index.
 */
void ListView::ScrollToIndex(std::size_t index) {
    if (grid_ && model_ && model_->count_) {
        index = std::min(index, model_->count_ - 1);
        if (GetBounds().width() <= 0 || GetBounds().height() <= 0) {
            grid_->pending_index_ = index;
            return;
        }
        ScrollTo(grid_->Top(index));
        grid_->anchor_ = index;
        return;
    }
    ScrollTo(model_ ? GetRowTop(*model_, std::min(index, model_->count_)) : 0);
}

/**
 * @brief Return the current scroll displacement after clamping to the viewport.
 * @return Logical distance from the start of the list.
 */
double ListView::GetScrollOffset() const noexcept {
    return offset_;
}

/**
 * @brief Adjust trailing space without rebuilding or rebinding the data rows.
 * @param inset New trailing extent in logical pixels.
 * @return True when the extent is finite and nonnegative.
 */
bool ListView::SetEndInset(float inset) {
    if (!std::isfinite(inset) || inset < 0) {
        return false;
    }
    if (end_inset_ != inset) {
        end_inset_ = inset;
        ReconcileRows();
        Invalidate();
    }
    return true;
}

/**
 * @brief Resolve an indexed boundary using either uniform or cumulative geometry.
 * @param model Row model that owns the geometry.
 * @param index Boundary index no greater than the model count.
 * @return Logical distance from the start of the list.
 */
double ListView::GetRowTop(const Model& model, std::size_t index) const noexcept {
    if (grid_) {
        return index == model.count_ ? grid_->Extent(index) : grid_->Top(index);
    }
    return model.heights_.IsEmpty() ? static_cast<double>(index) * row_height_
                                    : model.heights_.GetTop(index);
}

/**
 * @brief Size an absolute Yoga row while leaving its scroll translation in double precision.
 * @param row Realized model row.
 * @param model Geometry owner.
 * @param index Logical row index.
 * @param bar Whether to reserve vertical scrollbar space.
 */
void ListView::ApplyRowStyle(Element& row, const Model& model, std::size_t index, bool bar) {
    if (grid_) {
        const auto width  = grid_->Cell(index, 0).width();
        const auto height = static_cast<float>(grid_->height_);
        row.EditLayout([width, height](YGNodeRef node) {
            YGNodeStyleSetPositionType(node, YGPositionTypeAbsolute);
            YGNodeStyleSetPosition(node, YGEdgeLeft, 0);
            YGNodeStyleSetPosition(node, YGEdgeTop, 0);
            YGNodeStyleSetWidth(node, width);
            YGNodeStyleSetHeight(node, height);
        });
        return;
    }
    const auto height    = model.heights_.IsEmpty() ? row_height_ : model.heights_.GetHeight(index);
    const bool estimated = model.heights_.IsEstimated();
    row.EditLayout([bar, height, estimated](YGNodeRef node) {
        YGNodeStyleSetPositionType(node, YGPositionTypeAbsolute);
        YGNodeStyleSetPosition(node, YGEdgeLeft, 0);
        YGNodeStyleSetPosition(node, YGEdgeRight, bar ? scrollbar_gutter_width_ : 0);
        YGNodeStyleSetPosition(node, YGEdgeTop, 0);
        if (estimated) {
            YGNodeStyleSetHeightAuto(node);
        } else {
            YGNodeStyleSetHeight(node, height);
        }
    });
}

/**
 * @brief Refine cumulative positions from the heights of the realized rows.
 */
void ListView::UpdateMeasuredRows() {
    if (!model_ || model_ != realized_model_ || !model_->heights_.IsEstimated() || rows_.empty() ||
        reconciling_) {
        return;
    }
    auto&                      geometry = model_->heights_;
    std::array<float, 64>      measured;
    std::size_t                first = 0;
    std::size_t                count = 0;
    std::optional<std::size_t> anchor;
    double                     oldTop = 0;
    const auto                 commit = [&] {
        if (!anchor) {
            anchor = geometry.Find(offset_, false);
            oldTop = geometry.GetTop(*anchor);
        }
        static_cast<void>(geometry.SetRange(first, std::span(measured).first(count)));
        count = 0;
    };

    /*
     * Scan the realized rows once. Commit contiguous changes together and keep the
     * buffer bounded even when many very short rows fit in the viewport.
     */
    for (const auto& [index, row] : rows_) {
        const auto& bounds = row->GetBounds();
        if (!(bounds.width() > 0) || !std::isfinite(bounds.height())) {
            continue;
        }
        const auto height = std::clamp(bounds.height(), 1.f, 32767.f);
        if (height == geometry.GetKnownHeight(index)) {
            continue;
        }
        if (count != 0 && (index != first + count || count == measured.size())) {
            commit();
        }
        if (count == 0) {
            first = index;
        }
        measured[count++] = height;
    }
    if (count != 0) {
        commit();
    }
    if (anchor) {
        geometry.UpdateEstimate();
        PreserveScrollAnchor(*model_, *anchor, oldTop);
    }
}

/**
 * @brief Rebase the viewport and wheel trajectory while retaining the current reading position.
 * @param model Updated cumulative height index.
 * @param anchor Leading row before the geometry changed.
 * @param previousTop Former start of that row in logical pixels.
 */
void ListView::PreserveScrollAnchor(
    const Model& model,
    std::size_t  anchor,
    double       previousTop) noexcept {
    const auto top      = model.heights_.GetTop(anchor);
    auto       position = top + std::max(0.0, offset_ - previousTop);
    if (anchor < model.count_) {
        const auto bottom = model.heights_.GetTop(anchor + 1);
        position          = std::min(position, std::nextafter(bottom, top));
    }
    const auto delta = position - offset_;
    requested_offset_ += delta;
    scroll_motion_.Translate(delta);
}

/**
 * @brief Report the viewport-sized current row allocation.
 * @return Number of attached rows, excluding the scrollbar.
 */
std::size_t ListView::GetRealizedCount() const noexcept {
    return rows_.size();
}

/**
 * @brief Forget an externally removed row so reconciliation can restore its index.
 * @param child Direct child requested for removal.
 * @return Detached child, or null when it is unavailable or internally pinned.
 */
std::shared_ptr<Element> ListView::RemoveChild(const Element& child) {
    if (&child == scrollbar_.get()) {
        return {};
    }
    auto detached = ElementGroup::RemoveChild(child);
    if (detached) {
        if (const auto index = row_indices_.find(&child); index != row_indices_.end()) {
            rows_.erase(index->second);
            row_indices_.erase(index);
            reconcile_pending_ = true;
        }
    }
    return detached;
}

/**
 * @brief Reconcile rows when the layout viewport changes.
 */
void ListView::OnLayout() {
    UpdateMeasuredRows();
    ReconcileRows();
}

/**
 * @brief Adjust the current logical offset for wheel or trackpad input.
 * @param event Element-local pointer action.
 * @return True if the current list consumed the scroll input.
 */
bool ListView::OnPointer(const PointerEvent& event) {
    if (event.type_ != PointerEvent::Type::SCROLL) {
        if (event.type_ == PointerEvent::Type::DOWN || event.type_ == PointerEvent::Type::CANCEL) {
            scroll_motion_.Cancel();
        }
        return binding_ && HandleRowPointer(event);
    }
    const auto limit  = GetScrollLimit();
    const auto target = scroll_motion_.Handle(
        event, offset_, limit, HasDisplayClock(), Window::Clock::now(), GetBounds().height());
    if (!target) {
        return false;
    }
    if (*target != offset_) {
        ApplyScrollOffset(*target);
        static_cast<void>(EmitEvent(kScrollChangedEvent, static_cast<float>(*target / limit)));
    } else if (scroll_motion_.IsActive()) {
        Invalidate();
    }
    return true;
}

/**
 * @brief Discard the list's inertia and the velocity of any contact in progress.
 */
void ListView::OnScrollCancelled() noexcept {
    scroll_motion_.Cancel();
}

/**
 * @brief Read the scroll limit without scanning the logical model.
 * @return Maximum displacement in logical pixels.
 */
double ListView::GetScrollLimit() const noexcept {
    const auto content = model_ ? GetRowTop(*model_, model_->count_) : 0;
    return std::max(0.0, content + end_inset_ - GetBounds().height());
}

/**
 * @brief Report pending wheel motion before the next frame advances it.
 * @return True while the scroll step is animating.
 */
bool ListView::IsScrollAnimating() const noexcept {
    return scroll_motion_.IsActive();
}

/**
 * @brief Catch up to model mutations that ran out of synchronous reconciliation passes.
 * @param timestamp Current display frame time.
 * @return True while damped scrolling needs another display tick.
 */
bool ListView::OnFrame(Window::Clock::time_point timestamp) {
    const bool dragging = binding_ && ResumeBinding(timestamp);
    if (reconcile_pending_) {
        ReconcileRows();
    }
    if (scroll_motion_.IsActive()) {
        const auto limit = GetScrollLimit();
        if (const auto position = scroll_motion_.Advance(timestamp, limit)) {
            const auto previous = offset_;
            ApplyScrollOffset(*position);
            if (offset_ != previous && limit > 0) {
                static_cast<void>(
                    EmitEvent(kScrollChangedEvent, static_cast<float>(offset_ / limit)));
            }
        }
    }
    return dragging || scroll_motion_.IsActive();
}

/**
 * @brief Leave the Yoga row size stable and scroll only the drawn and hit-tested position.
 * @param child Direct child whose viewport position is needed.
 * @return Position relative to the current scroll offset, or zero for pinned children.
 */
SkPoint ListView::GetChildOffset(const Element& child) const noexcept {
    const auto row = row_indices_.find(&child);
    if (row == row_indices_.end()) {
        return SkPoint::Make(0, 0);
    }
    if (grid_) {
        const auto rect = grid_->Cell(row->second, offset_);
        return SkPoint::Make(rect.left(), rect.top());
    }
    const auto top = GetRowTop(*realized_model_, row->second) - offset_;
    return SkPoint::Make(0, static_cast<float>(top));
}

/**
 * @brief Apply reentrant model requests after the current row callback returns.
 */
void ListView::ReconcileRows() {
    reconcile_pending_ = true;
    if (reconciling_) {
        return;
    }
    reconciling_ = true;
    XOS::Common::ScopeExit finish([&]() noexcept { reconciling_ = false; });

    /*
     * A binder may keep asking for new work. Yield to the frame loop after a bounded batch.
     */
    for (int pass = 0; pass < 2 && reconcile_pending_; ++pass) {
        reconcile_pending_ = false;
        ReconcileVisibleRows();
    }
    if (reconcile_pending_) {
        Invalidate();
    }
}

/**
 * @brief Reconcile the visible range and update Yoga only when row sizes or membership change.
 */
void ListView::ReconcileVisibleRows() {
    if (realized_model_ != model_) {
        DiscardRows();
        realized_model_ = model_;
    }
    const auto model       = realized_model_;
    const auto count       = model ? model->count_ : 0;
    const auto viewport    = static_cast<double>(std::max(0.f, GetBounds().height()));
    bool       gridChanged = false;
    if (grid_) {
        const auto requested = requested_offset_;
        const auto bounds    = GetBounds();
        gridChanged          = grid_->Resolve(
            SkSize::Make(bounds.width(), bounds.height()),
            GetLayoutScale(),
            GetWritingDirection() == YGDirectionRTL,
            count,
            row_height_,
            end_inset_,
            show_scrollbar_,
            stable_scrollbar_gutter_,
            offset_,
            requested_offset_);
        if (requested != requested_offset_) {
            scroll_motion_.Translate(requested_offset_ - offset_);
        }
    }
    const auto rowsEnd = model ? GetRowTop(*model, count) : 0;
    const auto content = rowsEnd + end_inset_;
    offset_            = std::clamp(requested_offset_, 0.0, std::max(0.0, content - viewport));
    const bool bar     = show_scrollbar_ && viewport > 0 && content > viewport;
    const bool gutter  = show_scrollbar_ && (bar || stable_scrollbar_gutter_);
    scrollbar_->SetVisible(bar);
    scrollbar_->SetMetrics(content, viewport, offset_);

    if (viewport <= 0 || count == 0 || (grid_ && grid_->width_ <= 0)) {
        DiscardRows();
        return;
    }

    /*
     * The visible window is calculated in double precision, including at the end of very large
     * models.
     */
    const auto  top     = std::min(rowsEnd, offset_);
    const auto  bottom  = std::min(rowsEnd, offset_ + viewport);
    const auto& heights = model->heights_;
    const auto [first, last] =
        grid_ ? grid_->Range(offset_, viewport, count)
        : heights.IsEmpty()
            ? std::
                  pair{static_cast<std::size_t>(std::floor(top / row_height_)), static_cast<std::size_t>(std::ceil(bottom / row_height_))}
            : std::pair{heights.Find(top, false), heights.Find(bottom, true)};
    const auto overscan = grid_ ? grid_->columns_ : kOverscan;
    const auto end      = std::min(count, last + overscan);
    const auto begin    = first >= overscan ? first - overscan : 0;
    const bool restyle =
        gridChanged || laid_out_row_height_ != row_height_ || reserved_scrollbar_ != gutter;
    if (!restyle && first_visible_row_ == begin && end_visible_row_ == end &&
        rows_.size() == end - begin) {
        return;
    }
    const auto rowHeight = row_height_;
    for (auto it = rows_.begin(); it != rows_.end();) {
        if (it->first < begin || it->first >= end) {
            it = RecycleRow(it);
        } else {
            if (restyle) {
                ApplyRowStyle(*it->second, *model, it->first, gutter);
            }
            ++it;
        }
    }
    for (auto index = begin; index < end && !reconcile_pending_; ++index) {
        if (rows_.contains(index)) {
            continue;
        }
        RecycledRow recycled;
        if (!pool_.empty()) {
            recycled = std::move(pool_.back());
            pool_.pop_back();
        }
        const bool reuse = !recycled.row_.empty();
        auto       row   = reuse ? recycled.row_.mapped() : model->create_();
        if (reconcile_pending_ || !row || ContainsInputTarget(*row)) {
            continue;
        }
        const auto children  = GetChildren();
        const auto scrollbar = std::find(children.begin(), children.end(), scrollbar_);
        if (!InsertChild(static_cast<std::size_t>(scrollbar - children.begin()), row)) {
            continue;
        }
        if (reuse) {
            recycled.row_.key()      = index;
            recycled.index_.mapped() = index;
            rows_.insert(std::move(recycled.row_));
            row_indices_.insert(std::move(recycled.index_));
        } else {
            rows_.emplace(index, row);
            row_indices_.emplace(row.get(), index);
        }
        ApplyRowStyle(*row, *model, index, gutter);
        model->bind_(*row, index);
        if (row_indices_.contains(row.get())) {
            ApplyRowStyle(*row, *model, index, gutter);
            MarkChildPaintDirty(*row);
        }
    }
    laid_out_row_height_ = rowHeight;
    reserved_scrollbar_  = gutter;
    first_visible_row_   = begin;
    end_visible_row_     = end;
    if (pool_.size() > end - begin) {
        pool_.resize(end - begin);
    }
}

/**
 * @brief Move surviving entries to their new indices without rebinding them to different items.
 * @param dropped Number of entries evicted from the front of the model.
 */
void ListView::ShiftRealizedRows(std::size_t dropped) {
    auto row = rows_.begin();
    while (row != rows_.end() && row->first < dropped) {
        row = RecycleRow(row);
    }

    /*
     * Every new key precedes the corresponding old key, so an ascending pass can reuse nodes.
     */
    while (row != rows_.end()) {
        auto entry = rows_.extract(row++);
        entry.key() -= dropped;
        row_indices_.at(entry.mapped().get()) = entry.key();
        rows_.insert(row, std::move(entry));
    }
    first_visible_row_ = end_visible_row_ = 0;
}

/**
 * @brief Retire a realized row while respecting pointer capture and focus.
 * @param entry Row removed from the virtual viewport or model.
 * @return Next realized row after removal.
 */
ListView::RealizedRows::iterator ListView::RecycleRow(RealizedRows::iterator entry) {
    const bool reusable = !ContainsInputTarget(*entry->second);
    auto       row      = ElementGroup::RemoveChild(*entry->second);
    if (row && reusable) {
        const auto next = std::next(entry);
        pool_.push_back({rows_.extract(entry), row_indices_.extract(row.get())});
        return next;
    }
    row_indices_.erase(entry->second.get());
    return rows_.erase(entry);
}

/**
 * @brief Detach all model-generated children and discard their recycled instances.
 */
void ListView::DiscardRows() {
    for (const auto& [index, row] : rows_) {
        static_cast<void>(ElementGroup::RemoveChild(*row));
    }
    rows_.clear();
    row_indices_.clear();
    pool_.clear();
}
}
