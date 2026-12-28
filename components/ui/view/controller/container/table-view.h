#pragma once

#include "view/base/element-group.h"
#include "view/model/data-model.h"

namespace XOS::UI {

/** A virtual table. Positions are zero based. Row identities survive reordering. */
class TableView : public ElementGroup {
public:

    struct Column {
        std::string title_;
        float       width_                          = 144;
        bool        editable_                       = true;
        bool        operator==(const Column&) const = default;
    };

    struct Cell {
        RowId       id_;
        std::size_t column_;
        bool        operator==(const Cell&) const = default;
    };

    struct Viewport {
        // Half-open ranges. Frozen columns [0, frozen_) precede the scrollable range.
        std::size_t first_row_ = 0, end_row_ = 0;
        std::size_t frozen_ = 0, first_column_ = 0, end_column_ = 0;
        bool        operator==(const Viewport&) const = default;
    };

    struct Sort {
        std::size_t column_;
        bool        descending_;
        bool        operator==(const Sort&) const = default;
    };

    TableView();
    ~TableView() override;
    bool SetAttribute(std::string_view name, std::string_view value) override;
    bool SetDataModel(std::shared_ptr<DataModel> model);
    [[nodiscard]] std::shared_ptr<DataModel> GetDataModel() const noexcept;
    bool                                     SetColumns(std::span<const Column> columns);

    bool SetColumns(std::initializer_list<Column> columns) {
        return SetColumns(std::span(columns));
    }

    [[nodiscard]] std::span<const Column> GetColumns() const noexcept;
    bool                                  SetColumnWidth(std::size_t column, float width);
    bool                                  SetFrozenColumns(std::size_t count);
    bool                                  SetRowHeight(float height);
    bool                                  SetHeaderHeight(float height);
    void                                  SetEditable(bool enabled);
    void                                  SetSortable(bool enabled);
    /** A sort request never reads the entire dataset. The provider supplies the new order. */
    bool                              RequestSort(std::size_t column);
    [[nodiscard]] std::optional<Sort> GetSort() const noexcept;

    [[nodiscard]] Viewport            GetViewport() const noexcept;
    [[nodiscard]] std::size_t         GetRealizedCellCount() const noexcept;
    [[nodiscard]] double              GetScrollX() const noexcept;
    [[nodiscard]] double              GetScrollY() const noexcept;
    void                              ScrollTo(double x, double y);
    bool                              RevealCell(Cell cell);
    [[nodiscard]] std::optional<Cell> CellAt(SkPoint point) const noexcept;
    /** Clipped local cell rectangle. Offscreen or missing cells return null. */
    [[nodiscard]] std::optional<SkRect> GetCellBounds(Cell cell) const noexcept;
    [[nodiscard]] std::optional<Cell>   GetCurrentCell() const noexcept;
    bool                                SelectCell(Cell cell, bool extend = false);
    [[nodiscard]] bool                  IsCellSelected(Cell cell) const noexcept;
    bool                                BeginEdit();
    bool                                CommitEdit();
    void                                CancelEdit();
    [[nodiscard]] bool                  IsEditing() const noexcept;
    [[nodiscard]] std::string_view      GetEditError() const noexcept;
    /** TSV for an explicit transfer. No system clipboard access. */
    [[nodiscard]] std::optional<std::string> CopySelection() const;
    bool                                     Paste(std::string_view text);

private:

    friend class TreeTableView;

    struct State;
    class Editor;
    std::unique_ptr<State> state_;
    void                   Geometry();
    void                   Changed(const DataModel::Change& change);
    void                   PositionEditor();
    void                   EndEdit(bool focus);
    bool                   SubmitEdit(bool focus);
    bool                   Reject(std::string message);
    bool                   RequestPaste();
    void                   Activate(Cell cell);
    bool                   MoveTo(std::size_t row, std::size_t column, bool extend);
    void                   Offset(double x, double y);
    void                   OnLayout() override;
    void                   OnDraw(SkCanvas& canvas, const SkRect& bounds) override;
    bool                   OnPointer(const PointerEvent& event) override;
    void                   OnPointerLeave() noexcept override;
    void                   OnScrollCancelled() noexcept override;
    bool                   OnFrame(Window::Clock::time_point time) override;

    bool AcceptsFocus() const noexcept override {
        return true;
    }

    void       OnFocusChanged(bool focused) override;
    bool       OnTextInput(const TextInputEvent& event) override;
    bool       OnKeyInput(const KeyEvent& event) override;
    CursorKind GetDefaultCursorKindAt(SkPoint point, bool captured) const noexcept override;
    std::optional<std::u16string>    ReadOnlyClipboardSelection() const override;
    AccessibilityRole                GetAccessibilityRole() const noexcept override;
    void                             DescribeAccessibility(AccessibilityNode& node) const override;
    std::optional<AccessibilityNode> DescribeAccessibilityRow(
        AccessibilityRowId row) const override;
    std::optional<AccessibilityRowId> HitTestAccessibilityRow(
        SkPoint point) const noexcept override;
    bool PerformAccessibilityRowAction(AccessibilityRowId row, AccessibilityAction action) override;
};

}
