/**
 * @file table-view.h
 * @brief Present a virtualized grid of cells backed by stable row identifiers.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_VIEW_H
#define XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_VIEW_H

#include "../../base/element-group.h"
#include "../../model/data-model.h"

namespace XOS::UI {

/**
 * @brief A virtual table. Positions are zero based. Row identities survive reordering.
 */
class TableView : public ElementGroup {
public:

    /**
     * @brief Header, sizing and editing policy for a table column.
     */
    struct Column {
        /**
         * @brief Column heading shown above the scrollable rows.
         */
        std::string title_;

        /**
         * @brief Preferred column width in logical pixels.
         */
        float width_ = 144;

        /**
         * @brief Whether the inline editor may submit changes for this column.
         */
        bool editable_ = true;

        /**
         * @brief Compare the stored values for equality.
         * @return True when both values compare equal.
         */
        bool operator==(const Column&) const = default;
    };

    struct Cell;

    struct Viewport;

    struct Sort;

    /**
     * @brief Initialize the table view.
     */
    TableView();

    /**
     * @brief Release the resources retained by the table view instance.
     */
    ~TableView() override;

    /**
     * @brief Apply a declarative property or delegate an inherited attribute to the base view.
     * @param name Attribute name from the layout declaration.
     * @param value New property value.
     * @return True if the property was recognized and accepted.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Update the data model.
     * @param model Model supplying the row data.
     * @return True if the change to data model was accepted.
     */
    bool SetDataModel(std::shared_ptr<DataModel> model);

    /**
     * @brief Read the data model.
     * @return Shared data model, or null if unavailable.
     */
    [[nodiscard]] std::shared_ptr<DataModel> GetDataModel() const noexcept;

    /**
     * @brief Update the columns.
     * @param columns Column definitions in display order.
     * @return True if the change to columns was accepted.
     */
    bool SetColumns(std::span<const Column> columns);

    /**
     * @brief Update the columns.
     * @param columns Column definitions in display order.
     * @return True if the change to columns was accepted.
     */
    bool SetColumns(std::initializer_list<Column> columns) {
        return SetColumns(std::span(columns));
    }

    /**
     * @brief Read the columns.
     * @return The current columns.
     */
    [[nodiscard]] std::span<const Column> GetColumns() const noexcept;

    /**
     * @brief Resize one column and refresh the cumulative width index.
     * @param column Zero-based column position.
     * @param width Horizontal extent in the target coordinate space.
     * @return True if the change to column width was accepted.
     */
    bool SetColumnWidth(std::size_t column, float width);

    /**
     * @brief Keep the requested leading columns fixed during horizontal scrolling.
     * @param count Number of entries in the range.
     * @return True if the change to frozen columns was accepted.
     */
    bool SetFrozenColumns(std::size_t count);

    /**
     * @brief Update the row height.
     * @param height Vertical extent in the target coordinate space.
     * @return True if the change to row height was accepted.
     */
    bool SetRowHeight(float height);

    /**
     * @brief Update the header height.
     * @param height Vertical extent in the target coordinate space.
     * @return True if the change to header height was accepted.
     */
    bool SetHeaderHeight(float height);

    /**
     * @brief Update the editable.
     * @param enabled Editable to apply.
     */
    void SetEditable(bool enabled);

    /**
     * @brief Update the sortable.
     * @param enabled Sortable to apply.
     */
    void SetSortable(bool enabled);

    /**
     * @brief A sort request never reads the entire dataset. The provider supplies the new order.
     * @param column Zero-based column position.
     * @return True if the operation succeeds.
     */
    bool RequestSort(std::size_t column);

    /**
     * @brief Read the sort.
     * @return The matching value, or no value if unavailable.
     */
    [[nodiscard]] std::optional<Sort> GetSort() const noexcept;

    /**
     * @brief Read the half-open visible row and column ranges.
     * @return Current visible rows and columns.
     */
    [[nodiscard]] Viewport GetViewport() const noexcept;

    /**
     * @brief Count retained table cells used for the current visible ranges.
     * @return Number of cell views currently retained.
     */
    [[nodiscard]] std::size_t GetRealizedCellCount() const noexcept;

    /**
     * @brief Read the scroll x.
     * @return The current scroll x.
     */
    [[nodiscard]] double GetScrollX() const noexcept;

    /**
     * @brief Read the scroll y.
     * @return The current scroll y.
     */
    [[nodiscard]] double GetScrollY() const noexcept;

    /**
     * @brief Apply scroll offsets within the current content limits.
     * @param x Horizontal coordinate.
     * @param y Vertical coordinate.
     */
    void ScrollTo(double x, double y);

    /**
     * @brief Adjust scroll offsets to expose a target cell.
     * @param cell Row identity and column position.
     * @return True if the operation succeeds.
     */
    bool RevealCell(Cell cell);

    /**
     * @brief Resolve a viewport point to a stable row and column.
     * @param point Position to test in the target coordinate space.
     * @return The matching value, or no value if unavailable.
     */
    [[nodiscard]] std::optional<Cell> CellAt(SkPoint point) const noexcept;

    /**
     * @brief Clipped local cell rectangle. Offscreen or missing cells return null.
     * @param cell Row identity and column position.
     * @return The matching value, or no value if unavailable.
     */
    [[nodiscard]] std::optional<SkRect> GetCellBounds(Cell cell) const noexcept;

    /**
     * @brief Read the current cell.
     * @return The matching value, or no value if unavailable.
     */
    [[nodiscard]] std::optional<Cell> GetCurrentCell() const noexcept;

    /**
     * @brief Move the active cell and optionally extend the selection.
     * @param cell Row identity and column position.
     * @param extend Whether to retain the current selection anchor.
     * @return True if the operation succeeds.
     */
    bool SelectCell(Cell cell, bool extend = false);

    /**
     * @brief Check whether the table view is cell selected.
     * @param cell Row identity and column position.
     * @return True if the requested cell is in the selection.
     */
    [[nodiscard]] bool IsCellSelected(Cell cell) const noexcept;

    /**
     * @brief Open the cell editor using the provider's current value.
     * @return True if the operation succeeds.
     */
    bool BeginEdit();

    /**
     * @brief Validate the active editor value before updating the model.
     * @return True if the operation succeeds.
     */
    bool CommitEdit();

    /**
     * @brief Discard the pending cell change and close the editor.
     */
    void CancelEdit();

    /**
     * @brief Check whether the table view is editing.
     * @return True when the table view is editing.
     */
    [[nodiscard]] bool IsEditing() const noexcept;

    /**
     * @brief Read the diagnostic from the latest rejected cell edit.
     * @return The current edit error.
     */
    [[nodiscard]] std::string_view GetEditError() const noexcept;

    /**
     * @brief TSV for an explicit transfer. No system clipboard access.
     * @return The matching value, or no value if unavailable.
     */
    [[nodiscard]] std::optional<std::string> CopySelection() const;

    /**
     * @brief Apply clipboard text starting at the current cell.
     * @param text Text supplied by the caller.
     * @return True if the operation succeeds.
     */
    bool Paste(std::string_view text);

private:

    friend class TreeTableView;

    struct State;
    class Editor;

    /**
     * @brief Private view state owning the editor, viewport geometry and paint caches.
     */
    std::unique_ptr<State> state_;

    /**
     * @brief Resolve the table geometry for the current viewport.
     */
    void Geometry();

    /**
     * @brief Update the table after a model change.
     * @param change Description of the committed model change.
     */
    void Changed(const DataModel::Change& change);

    /**
     * @brief Fit the active editor to its cell after scrolling or resizing.
     */
    void PositionEditor();

    /**
     * @brief Close the cell editor and restore table interaction.
     * @param focus Focus.
     */
    void EndEdit(bool focus);

    /**
     * @brief Submit a pending value to the editable column provider.
     * @param focus Focus.
     * @return True if the operation succeeds.
     */
    bool SubmitEdit(bool focus);

    /**
     * @brief Preserve the edit failure for display to the user.
     * @param message User-visible message text.
     * @return True if the operation succeeds.
     */
    bool Reject(std::string message);

    /**
     * @brief Request clipboard text for the current editing target.
     * @return True if the operation succeeds.
     */
    bool RequestPaste();

    /**
     * @brief Invoke the default action for a table cell.
     * @param cell Row identity and column position.
     */
    void Activate(Cell cell);

    /**
     * @brief Navigate to the requested row and column.
     * @param row Zero-based row position.
     * @param column Zero-based column position.
     * @param extend Whether to retain the current selection anchor.
     * @return True if the operation succeeds.
     */
    bool MoveTo(std::size_t row, std::size_t column, bool extend);

    /**
     * @brief Determine the scroll displacement of the table content.
     * @param x Horizontal coordinate.
     * @param y Vertical coordinate.
     */
    void Offset(double x, double y);

    /**
     * @brief Reconcile dependent geometry with the latest layout bounds.
     */
    void OnLayout() override;

    /**
     * @brief Paint the visible content in local coordinates using the current interaction state.
     * @param canvas Canvas borrowed for the drawing operation.
     * @param bounds Rectangle delimiting the operation.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    /**
     * @brief Handle a pointer sample in local view coordinates.
     * @param event Input or control event being dispatched.
     * @return True if the control handled the pointer event.
     */
    bool OnPointer(const PointerEvent& event) override;

    /**
     * @brief Clear transient hover feedback when the pointer leaves.
     */
    void OnPointerLeave() noexcept override;

    /**
     * @brief End the active scroll gesture without applying further momentum.
     */
    void OnScrollCancelled() noexcept override;

    /**
     * @brief Advance pending work at the host frame timestamp.
     * @param time Frame timestamp supplied by the host.
     * @return True when another animation frame is needed.
     */
    bool OnFrame(Window::Clock::time_point time) override;

    /**
     * @brief Check whether the control can receive keyboard focus.
     * @return True if the control is eligible for keyboard focus.
     */
    bool AcceptsFocus() const noexcept override {
        return true;
    }

    /**
     * @brief Update keyboard interaction and appearance after a focus change.
     * @param focused Whether the element has keyboard focus.
     */
    void OnFocusChanged(bool focused) override;

    /**
     * @brief Route text editing commands from the native input system.
     * @param event Input or control event being dispatched.
     * @return True if the input was consumed.
     */
    bool OnTextInput(const TextInputEvent& event) override;

    /**
     * @brief Handle a physical key event before text input processing.
     * @param event Input or control event being dispatched.
     * @return True if the key was handled.
     */
    bool OnKeyInput(const KeyEvent& event) override;

    /**
     * @brief Choose a cursor for the interaction under the pointer.
     * @param point Position to test in the target coordinate space.
     * @param captured Captured.
     * @return Cursor to display at the supplied position.
     */
    CursorKind GetDefaultCursorKindAt(SkPoint point, bool captured) const noexcept override;

    /**
     * @brief Build a clipboard snapshot without changing the selected cells.
     * @return The matching value, or no value if unavailable.
     */
    std::optional<std::u16string> ReadOnlyClipboardSelection() const override;

    /**
     * @brief Identify the native accessibility role exposed by this control.
     * @return Role reported to the native accessibility bridge.
     */
    AccessibilityRole GetAccessibilityRole() const noexcept override;

    /**
     * @brief Populate the semantic description consumed by the platform accessibility bridge.
     * @param node Node being processed in the hierarchy.
     */
    void DescribeAccessibility(AccessibilityNode& node) const override;

    /**
     * @brief Describe a virtual row without requiring a persistent view for it.
     * @param row Zero-based row position.
     * @return The matching value, or no value if unavailable.
     */
    std::optional<AccessibilityNode> DescribeAccessibilityRow(
        AccessibilityRowId row) const override;

    /**
     * @brief Locate the accessible row under a point in the current viewport.
     * @param point Position to test in the target coordinate space.
     * @return The matching row identity, or no value if unavailable.
     */
    std::optional<AccessibilityRowId> HitTestAccessibilityRow(
        SkPoint point) const noexcept override;

    /**
     * @brief Forward an accessibility request to the corresponding row.
     * @param row Zero-based row position.
     * @param action Action to perform.
     * @return True if the operation succeeds.
     */
    bool PerformAccessibilityRowAction(AccessibilityRowId row, AccessibilityAction action) override;
};

}

#include "table-cell.h"

#include "table-viewport.h"

#include "table-sort.h"

#endif  // XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_VIEW_H
