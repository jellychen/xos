/**
 * @file list-view.h
 * @brief Declares a virtualized list for large logical datasets.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_CONTAINER_LIST_VIEW_H
#define NXR_UI_VIEW_CONTROLLER_CONTAINER_LIST_VIEW_H

#include "../../base/element-group.h"
#include "list-row-heights.h"
#include "../../model/data-model.h"
#include "scroll-motion.h"

#include <span>
#include <unordered_map>

namespace XOS::UI {

class ScrollBar;
class DragDrop;

namespace Detail {
class TreeRow;
struct GridLayout;
}

/**
 * @brief Displays a fixed- or variable-height row model using viewport-sized view allocations.
 * @details Row binders may update the supplied row's attributes and subtree. Model changes
 *          requested by a row callback are deferred until it returns. The list owns its rows.
 */
class ListView : public ElementGroup {
public:

    /**
     * @brief Creates a detached reusable row view.
     */
    using CreateRow = std::function<std::shared_ptr<Element>()>;

    /**
     * @brief Updates a reusable view for an absolute model index.
     */
    using BindRow = std::function<void(Element&, std::size_t)>;

    /**
     * @brief Determines how a prefix removal updates the bindings of surviving views.
     */
    enum class RetainedRowBinding {
        /**
         * @brief Run the binder for retained views with their shifted absolute indices.
         */
        REBIND,

        /**
         * @brief Keep the existing binding when the record and its presentation are unchanged.
         */
        KEEP,
    };

    /**
     * @brief Reads an accessible name from logical data, independent of the recycled row view.
     */
    using DescribeRow = std::function<std::string(std::size_t)>;

    /**
     * @brief Invokes a logical row's default action from an assistive client.
     */
    using ActivateRow = std::function<void(std::size_t)>;

    /**
     * @brief Reads whether an accessible logical row accepts activation.
     */
    using IsRowEnabled = std::function<bool(std::size_t)>;

    /**
     * @brief Create an empty list with an internal scrollbar.
     */
    ListView();

    /**
     * @brief Disconnect the internal scrollbar before destroying this container.
     */
    ~ListView() override;

    /**
     * @brief Apply row-height, scrollbar and inherited attributes.
     * @param name Declarative property name.
     * @param value Property token.
     * @return True if recognized and applied.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Change the logical height used by a uniform-height list.
     * @param height Finite height in logical pixels, in the range 1 through 32767.
     * @return True when the height was accepted.
     */
    bool SetRowHeight(float height);

    /**
     * @brief Logical width reserved for an active or stable scrollbar gutter.
     */
    static constexpr float scrollbar_gutter_width_ = 12;

    /**
     * @brief Replace the virtual model and row callbacks.
     * @param count Number of logical rows, up to INT32_MAX.
     * @param create Factory for detached row views. Required when count is nonzero.
     * @param bind Row update callback receiving a reusable view and its absolute index.
     * @return True on successful model assignment.
     */
    bool SetItems(std::size_t count, CreateRow create, BindRow bind);

    /**
     * @brief Bind a stable-ID model. Default rows are labels. Custom rows may use the existing
     * factory pair.
     * @param data Data supplied by the caller.
     * @param create Create for data model.
     * @param bind Bind for data model.
     * @return True if the change to data model was accepted.
     */
    bool SetDataModel(std::shared_ptr<DataModel> data, CreateRow create = {}, BindRow bind = {});

    /**
     * @brief Read the data model.
     * @return Shared data model, or null if unavailable.
     */
    [[nodiscard]] std::shared_ptr<DataModel> GetDataModel() const noexcept;

    /**
     * @brief Update the drag drop.
     * @param group Group for drag drop.
     * @return True if the change to drag drop was accepted.
     */
    bool SetDragDrop(std::shared_ptr<DragDrop> group);

    /**
     * @brief Update the multi select.
     * @param enabled Multi select to apply.
     */
    void SetMultiSelect(bool enabled) noexcept {
        multi_select_ = enabled;
    }

    /**
     * @brief Check whether the list view is multi select.
     * @return True when the list view is multi select.
     */
    [[nodiscard]] bool IsMultiSelect() const noexcept {
        return multi_select_;
    }

    /**
     * @brief Locate a row using the current scroll offset and row heights.
     * @param point Position to test in the target coordinate space.
     * @return The matching position, or no value if unavailable.
     */
    [[nodiscard]] std::optional<std::size_t> RowAt(SkPoint point) const noexcept;

    /**
     * @brief Return the view currently bound to the requested logical row.
     * @param index Zero-based position in the collection.
     * @return Realized row view, or null for a row outside the retained range.
     */
    [[nodiscard]] std::shared_ptr<Element> GetRealizedRow(std::size_t index) const noexcept;

    /**
     * @brief Resize a uniform-height model while retaining and reusing its rows.
     * @param count New logical count, including zero, up to INT32_MAX.
     * @param dropped Number of old rows removed from the front. Retained rows shift by this count.
     * @param binding Whether surviving views need another bind after their index changes.
     * @details Update the source first. With KEEP, use RefreshItems for any changed record or
     *          presentation that depends on its new index. Newly realized rows always bind.
     * @return True if the model is uniform and no row callback is running.
     */
    bool SetUniformItemCount(
        std::size_t        count,
        std::size_t        dropped = 0,
        RetainedRowBinding binding = RetainedRowBinding::REBIND);

    /**
     * @brief Replace the model with known logical heights indexed by cumulative position.
     * @param heights One finite height in the range 1 to 32767 per row.
     * @param create Factory for detached reusable rows.
     * @param bind Callback applying data at an absolute model index.
     * @return True on success, or false if the model or a height is invalid.
     */
    bool SetSizedItems(std::span<const float> heights, CreateRow create, BindRow bind);

    /**
     * @brief Use intrinsic row heights with estimated positions for unmeasured rows.
     * @param count Logical row count, up to INT32_MAX.
     * @param estimate Initial row height in logical pixels, between 1 and 32767.
     * @param create Factory for detached reusable rows.
     * @param bind Callback applying data to a realized row's content.
     * @return True when the estimated model was installed.
     */
    bool SetMeasuredItems(std::size_t count, float estimate, CreateRow create, BindRow bind);

    /**
     * @brief Expose the current and subsequent row models to assistive clients.
     * @param describe Read-only name callback for a logical index. Empty removes row semantics.
     * @param activate Optional callback invoking the same action as pointer or keyboard input.
     * @param enabled Optional read-only predicate for individual row activation.
     */
    void
    SetAccessibleRows(DescribeRow describe, ActivateRow activate = {}, IsRowEnabled enabled = {});

    /**
     * @brief Extend a variable-height model after its data source appends a row.
     * @param height Logical height of the appended item, between 1 and 32767.
     * @return True when the current model accepted the new boundary.
     */
    bool AppendSizedItem(float height);

    /**
     * @brief Append known row heights and optionally retire a prefix in one model update.
     * @param heights Logical heights from 1 through 32767 for appended data, in source order.
     * @param dropped Number of rows removed from the front of the previous model.
     * @param binding Whether surviving views need another bind after their index changes.
     * @return True when the entire update was accepted by the indexed model.
     * @details Update application data before calling. Retained visible rows keep their component
     *          identity and reading anchor. The binding rules are the same as SetUniformItemCount.
     *          Prefix removal cannot run during a row binder or factory callback.
     */
    bool UpdateSizedItems(
        std::span<const float> heights,
        std::size_t            dropped = 0,
        RetainedRowBinding     binding = RetainedRowBinding::REBIND);

    /**
     * @brief Grow or advance an intrinsic-height list without measuring offscreen additions.
     * @param appended Number of new rows whose heights will be measured when realized.
     * @param dropped Number of rows removed from the start of the previous model.
     * @param binding Whether surviving views need another bind after their index changes.
     * @return True when the entire update was accepted by the estimated model.
     * @see UpdateSizedItems for data ordering and anchor behavior.
     */
    bool UpdateMeasuredItems(
        std::size_t        appended,
        std::size_t        dropped = 0,
        RetainedRowBinding binding = RetainedRowBinding::REBIND);

    /**
     * @brief Change a variable row's height while preserving the scroll anchor above the viewport.
     * @param index Absolute item index.
     * @param height New logical height, between 1 and 32767 inclusive.
     * @return True when the model is stable and the new height is valid.
     */
    bool SetItemHeight(std::size_t index, float height);

    /**
     * @brief Change a contiguous range of row heights and reconcile the viewport once.
     * @param first First affected index. An empty range can begin at the model end.
     * @param heights Logical heights between 1 and 32767 inclusive, in model order.
     * @return True for a valid update to a stable variable-height model. A rejected update
     *         leaves the existing heights intact.
     */
    bool SetItemHeights(std::size_t first, std::span<const float> heights);

    /**
     * @brief Rebind one item's existing row without replacing the list model.
     * @param index Absolute item index. Offscreen items are bound when next realized.
     * @return True if the model is stable and the index is valid.
     */
    bool RefreshItem(std::size_t index);

    /**
     * @brief Rebind only realized rows intersecting a changed interval in the data source.
     * @param first First changed absolute index.
     * @param count Number of changed rows.
     * @return True when the range is valid and the list can run the updates.
     */
    bool RefreshItems(std::size_t first, std::size_t count);

    /**
     * @brief Scroll by absolute logical pixel offset.
     * @param offset Desired logical position, clamped to the current range.
     */
    void ScrollTo(double offset);

    /**
     * @brief Enable wheel damping and native trackpad momentum for this list.
     * @param enabled True for smooth scrolling, the default.
     */
    void SetSmoothScrolling(bool enabled) noexcept;

    /**
     * @brief Scroll to the beginning of the given list item.
     * @param index Absolute model index.
     */
    void ScrollToIndex(std::size_t index);

    /**
     * @brief Read the current clamped position in logical pixels.
     * @return Displacement from the start of the list.
     */
    [[nodiscard]] double GetScrollOffset() const noexcept;

    /**
     * @brief Reserve scrollable space after the data rows, without adding a logical item.
     * @param inset Finite nonnegative extent in logical pixels.
     * @return True when the inset was accepted.
     */
    bool SetEndInset(float inset);

    /**
     * @brief Read the maximum logical offset for the current viewport.
     * @return Scrollable distance in logical pixels, including the end inset.
     */
    [[nodiscard]] double GetScrollLimit() const noexcept;

    /**
     * @brief Check for a wheel animation that has not reached its target.
     * @return True while a native frame is still needed for scrolling.
     */
    [[nodiscard]] bool IsScrollAnimating() const noexcept;

    /**
     * @brief Query the number of instantiated visible and overscan rows.
     * @return Count of attached row views.
     */
    [[nodiscard]] std::size_t GetRealizedCount() const noexcept;

    /**
     * @brief Detach a child while keeping model bookkeeping consistent.
     * @param child Direct child other than the list's pinned scrollbar.
     * @return Detached child, or null when removal is unavailable.
     */
    std::shared_ptr<Element> RemoveChild(const Element& child) override;

private:

    friend class ConsoleView;
    friend class TreeView;
    friend class GridView;

    /**
     * @brief Exclusively owned grid released with the list view.
     */
    std::unique_ptr<Detail::GridLayout> grid_;
    friend class Detail::TreeRow;
    struct DataBinding;

    /**
     * @brief Shared binding retained while the list view needs it.
     */
    std::shared_ptr<DataBinding> binding_;

    /**
     * @brief Foreground color applied to normal row content.
     */
    SkColor row_ink_ = 0xFF20242D;

    /**
     * @brief Fill used to indicate a selected row.
     */
    SkColor row_selection_ = 0xFFDFE9FA;

    /**
     * @brief Fill used for pointer feedback over a row.
     */
    SkColor row_hover_ = 0xFFF0F2F6;

    /**
     * @brief Whether the control permits selecting several rows at once.
     */
    bool multi_select_ = false;

    /**
     * @brief Detach observers and retire the active row source.
     */
    void UnbindData();

    /**
     * @brief Reconcile the realized range and selection with a model notification.
     * @param change Description of the committed model change.
     */
    void ApplyDataChange(const DataModel::Change& change);

    /**
     * @brief Rebind visible rows after their underlying data changes.
     */
    void RefreshBoundRows();

    /**
     * @brief Refresh selection feedback on realized rows.
     */
    void UpdateRowSelection();

    /**
     * @brief Resume model notifications after a deferred reconciliation.
     * @param timestamp Frame timestamp supplied by the host.
     * @return True if the operation succeeds.
     */
    bool ResumeBinding(Window::Clock::time_point timestamp);

    /**
     * @brief Retire pending drag feedback and the active row transfer.
     */
    void CancelRowDrag();

    /**
     * @brief Synchronize a recycled row with its selection state.
     * @param row Zero-based row position.
     */
    void StyleBoundRow(Element& row) const;

    /**
     * @brief Forward activation to the row identified by its model position.
     * @param index Zero-based position in the collection.
     */
    void ActivateItem(std::size_t index);

    /**
     * @brief Translate pointer input into row selection and activation.
     * @param event Input or control event being dispatched.
     * @return True if the event was handled.
     */
    bool HandleRowPointer(const PointerEvent& event);

    /**
     * @brief Read the paint border.
     * @return The current paint border.
     */
    Detail::PaintBorderStyle GetPaintBorder() const noexcept override;

    /**
     * @brief Check whether the control can receive keyboard focus.
     * @return True if the control is eligible for keyboard focus.
     */
    bool AcceptsFocus() const noexcept override {
        return binding_ != nullptr;
    }

    /**
     * @brief Route text editing commands from the native input system.
     * @param event Input or control event being dispatched.
     * @return True if the input was consumed.
     */
    bool OnTextInput(const TextInputEvent& event) override;

    /**
     * @brief Update keyboard interaction and appearance after a focus change.
     * @param focused Whether the element has keyboard focus.
     */
    void OnFocusChanged(bool focused) override;

    /**
     * @brief Position the insertion marker without modifying the model.
     * @param point Position to test in the target coordinate space.
     */
    void PreviewDrop(std::optional<SkPoint> point);

    /**
     * @brief Find the insertion boundary for a row drop.
     * @param point Position to test in the target coordinate space.
     * @return Insertion boundary in display order.
     */
    std::size_t InsertionIndex(SkPoint point) const noexcept;

    /**
     * @brief Move the current row and optionally extend the selected range.
     * @param index Zero-based position in the collection.
     * @param forward True to search toward increasing indices.
     * @param extend Whether to retain the current selection anchor.
     * @return True if the operation succeeds.
     */
    bool MoveSelectionTo(std::size_t index, bool forward, bool extend);

    /**
     * @brief Scroll the requested row into the visible range.
     * @param index Zero-based position in the collection.
     */
    void RevealIndex(std::size_t index);

    /**
     * @brief Replace a uniform model's visible projection without dropping its row pool.
     * @param count New logical row count.
     * @param offset Restored viewport offset in logical pixels.
     * @param firstChanged First row whose contents or accessibility identity changed.
     */
    void ReplaceUniformProjection(std::size_t count, double offset, std::size_t firstChanged);

    /**
     * @brief Expose the virtual model as a list when semantic callbacks have been installed.
     * @return LIST when enabled for accessibility, or NONE otherwise.
     */
    [[nodiscard]] AccessibilityRole GetAccessibilityRole() const noexcept override;

    /**
     * @brief Collect the row count and visible index interval without reading row labels.
     * @param node List properties being resolved by the host.
     */
    void DescribeAccessibility(AccessibilityNode& node) const override;

    /**
     * @brief Resolve a row's contents and list-local geometry independently of recycled views.
     * @param row Generation and absolute index kept by the native adapter.
     * @return Live row, or empty if its model is no longer current.
     */
    [[nodiscard]] std::optional<AccessibilityNode> DescribeAccessibilityRow(
        AccessibilityRowId row) const override;

    /**
     * @brief Locate the logical row under a point using the cumulative height index.
     * @param point Position in the list's logical viewport.
     * @return Row identity, or no value over the scrollbar or empty space.
     */
    [[nodiscard]] std::optional<AccessibilityRowId> HitTestAccessibilityRow(
        SkPoint point) const noexcept override;

    /**
     * @brief Compute the accessible row width excluding the internal scrollbar.
     * @return Row width in logical pixels.
     */
    [[nodiscard]] float GetAccessibilityRowWidth() const noexcept;

    /**
     * @brief Reveal or activate a logical row in the current model.
     * @param row Generation and absolute index kept by the native adapter.
     * @param action Assistive client request.
     * @return True when the current model handles the request.
     */
    bool PerformAccessibilityRowAction(AccessibilityRowId row, AccessibilityAction action) override;

    /**
     * @brief Verify that an index still identifies the same logical row model.
     * @param row Generation and absolute index supplied by the adapter.
     * @return True while the row remains addressable in the current model.
     */
    [[nodiscard]] bool HasAccessibilityRow(AccessibilityRowId row) const noexcept;

    /**
     * @brief Keep recyclable row instances behind the container's semantic boundary.
     * @return False because row semantics are supplied by the logical model.
     */
    [[nodiscard]] bool ExposesAccessibleDescendants() const noexcept override;

    /**
     * @brief Row model retained through calls into application code.
     */
    struct Model {
        /**
         * @brief Number of logical rows in the data source.
         */
        std::size_t count_;

        /**
         * @brief Factory for a detached row view.
         */
        CreateRow create_;

        /**
         * @brief Binder for the data at an absolute row index.
         */
        BindRow bind_;

        /**
         * @brief Mutable cumulative height index, empty for uniform rows.
         */
        Detail::ListRowHeights heights_;
    };

    /**
     * @brief Publish a validated model and reconcile it when callbacks permit.
     * @param model Model to retain, or empty to clear the list.
     * @param binding Binding for model.
     */
    void SetModel(std::shared_ptr<Model> model, std::shared_ptr<DataBinding> binding = {});

    /**
     * @brief Validate and apply a rolling update to an indexed list.
     * @param appended Number of tail rows to add.
     * @param dropped Number of old leading rows to remove.
     * @param heights Borrowed known heights, or no value for an unmeasured suffix.
     * @param binding Whether surviving views need another bind after their index changes.
     * @return True when the full update was installed.
     */
    bool UpdateIndexedItems(
        std::size_t                           appended,
        std::size_t                           dropped,
        std::optional<std::span<const float>> heights,
        RetainedRowBinding                    binding);

    /**
     * @brief Look up a row boundary or the end of the list.
     * @param model Model being scrolled or drawn.
     * @param index Boundary index from zero to the row count.
     * @return Absolute logical position.
     */
    [[nodiscard]] double GetRowTop(const Model& model, std::size_t index) const noexcept;

    /**
     * @brief Keep a realized row at a viewport-relative Yoga origin with indexed height.
     * @param row Row receiving the list-owned layout properties.
     * @param model Row model defining its logical height.
     * @param index Absolute item index.
     * @param bar True when a vertical scrollbar reserves right-edge space.
     */
    void ApplyRowStyle(Element& row, const Model& model, std::size_t index, bool bar);

    /**
     * @brief Update the height index from the rows Yoga just measured.
     */
    void UpdateMeasuredRows();

    /**
     * @brief Carry the visible row and pending wheel movement across a height correction.
     * @param model Current sized model after updating measurements.
     * @param anchor Leading row in the previous geometry.
     * @param previousTop Leading row's old offset in logical pixels.
     */
    void PreserveScrollAnchor(const Model& model, std::size_t anchor, double previousTop) noexcept;

    /**
     * @brief Reconcile row views whenever Yoga changes the viewport size.
     */
    void OnLayout() override;

    /**
     * @brief Consume a wheel delta only when the list scrolls.
     * @param event Element-local pointer event.
     * @return True if this list moved.
     */
    bool OnPointer(const PointerEvent& event) override;

    /**
     * @brief Stop ongoing motion when the list loses finger scroll ownership.
     */
    void OnScrollCancelled() noexcept override;

    /**
     * @brief Retry model changes deferred by callbacks in the previous layout or frame.
     * @param timestamp Current UI frame time.
     * @return False because row updates request invalidation directly.
     */
    bool OnFrame(Window::Clock::time_point timestamp) override;

    /**
     * @brief Clamp and apply scrolling without interrupting the active animation.
     * @param offset Requested logical position.
     */
    void ApplyScrollOffset(double offset);

    /**
     * @brief Translate each managed row from its absolute content position into the viewport.
     * @param child Direct child being drawn or hit tested.
     * @return Element-local scroll translation for a model row, or zero for other children.
     */
    [[nodiscard]] SkPoint GetChildOffset(const Element& child) const noexcept override;

    /**
     * @brief Serialize reconciliation while row factories and binders call application code.
     */
    void ReconcileRows();

    /**
     * @brief Reuse and lay out rows in one pass against the current model and viewport.
     */
    void ReconcileVisibleRows();

    /**
     * @brief Retain surviving row identities after removal of a logical prefix.
     * @param dropped Number of entries removed from the start of the model.
     */
    void ShiftRealizedRows(std::size_t dropped);

    /**
     * @brief Realized views ordered by their logical model indices.
     */
    using RealizedRows = std::map<std::size_t, std::shared_ptr<Element>>;
    using RowIndices   = std::unordered_map<const Element*, std::size_t>;

    /**
     * @brief Keep both map nodes with the detached row. Their allocators stay with the same list.
     */
    struct RecycledRow;

    /**
     * @brief Detach a row and retain it for reuse if no input session references it.
     * @param entry Realized row to remove.
     * @return Iterator to the next realized row.
     */
    RealizedRows::iterator RecycleRow(RealizedRows::iterator entry);

    /**
     * @brief Remove and release all rows instantiated by the current model.
     */
    void DiscardRows();

    /**
     * @brief Most recently requested row model.
     */
    std::shared_ptr<Model> model_;

    /**
     * @brief Nonvisual row description retained across a potentially reentrant read.
     */
    std::shared_ptr<const DescribeRow> describe_accessible_row_;

    /**
     * @brief Optional logical row activation retained across an application callback.
     */
    std::shared_ptr<const ActivateRow> activate_accessible_row_;

    /**
     * @brief Per-row enabled state exposed through the native accessibility tree.
     */
    std::shared_ptr<const IsRowEnabled> accessible_row_enabled_;

    /**
     * @brief Identity shared by all handle indices of this model and semantic configuration.
     */
    std::uint64_t accessibility_generation_ = 1;

    /**
     * @brief Model used by the realized rows and the reuse pool.
     */
    std::shared_ptr<const Model> realized_model_;

    /**
     * @brief Fixed height per item in logical pixels, at least one.
     */
    float row_height_ = 36;

    /**
     * @brief Scrollable logical pixels after the last data row.
     */
    float end_inset_ = 0;

    /**
     * @brief Desired unbounded-from-above geometry request, used on first layout.
     */
    double requested_offset_ = 0;

    /**
     * @brief Clamped double-precision scroll offset.
     */
    double offset_ = 0;

    /**
     * @brief Frame-driven damping state for wheel input.
     */
    Detail::ScrollMotion scroll_motion_;

    /**
     * @brief Height applied to retained rows in the last reconciliation.
     */
    float laid_out_row_height_ = 0;

    /**
     * @brief First absolute index in the last overscanned visible range.
     */
    std::size_t first_visible_row_ = 0;

    /**
     * @brief One past the last absolute index in the overscanned visible range.
     */
    std::size_t end_visible_row_ = 0;

    /**
     * @brief Realized rows keyed by their absolute data source index.
     */
    RealizedRows rows_;

    /**
     * @brief Absolute indices of managed children, used for paint and input transforms.
     */
    RowIndices row_indices_;

    /**
     * @brief Detached row views awaiting reuse, bounded by the viewport size.
     */
    std::vector<RecycledRow> pool_;

    /**
     * @brief Internal scrollbar attached to the right edge of the viewport.
     */
    std::shared_ptr<ScrollBar> scrollbar_;

    /**
     * @brief True while the viewport reserves right-edge scrollbar space.
     */
    bool show_scrollbar_ = true;

    /**
     * @brief Preserve the right gutter even when the rows fit inside the viewport.
     */
    bool stable_scrollbar_gutter_ = false;

    /**
     * @brief Whether retained row styles currently reserve space for the scrollbar.
     */
    bool reserved_scrollbar_ = false;

    /**
     * @brief True while one reconciliation owns the list's row bookkeeping.
     */
    bool reconciling_ = false;

    /**
     * @brief A callback or a failed reconciliation left another pass to run.
     */
    bool reconcile_pending_ = false;
};

}

#include "recycled-row.h"
#endif
