/**
 * @file table-impl.h
 * @brief Share visible ranges, column metrics and reusable paint state across table operations.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_IMPL_H
#define XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_IMPL_H

#include "table-colors.h"
#include "table-cache.h"
#include "table-text.h"
#include "table-numbers.h"
#include "table-rounded.h"
#include "table-outline-slot.h"
#include "table-shape.h"
#include "table-view.h"
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
#include "tree-table-view.h"
#endif
#include "include/core/SkPath.h"
#include "list-row-heights.h"
#include "scroll-motion.h"
#include "../basic/label.h"
#include "../basic/scroll-bar.h"
#include "../basic/text-field.h"
#include "../../attr/attributes.h"
#include "common/functional/scope-exit.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::UI {

/**
 * @brief The live editor is the only child. Text, geometry and hit testing are independent
 * of the recycled cells. Every scan over the cache visits the two visible ranges.
 */
struct TableView::State {
    /**
     * @brief Smallest permitted column width in logical pixels.
     */
    static constexpr float min_width_ = 44;

    /**
     * @brief Upper bound for column resizing in logical pixels.
     */
    static constexpr float max_width_ = 32767;

    /**
     * @brief Space reserved for a scrollbar in logical pixels.
     */
    static constexpr float gutter_ = 11;

    /**
     * @brief Maximum cell count accepted in a clipboard transfer.
     */
    static constexpr std::size_t max_transfer_cells_ = 100000;

    /**
     * @brief Maximum UTF-8 byte count accepted in one clipboard transfer.
     */
    static constexpr std::size_t max_transfer_bytes_ = 8 * 1024 * 1024;

    /*
     * Only short numeric runs with complete font coverage bypass paragraph layout.
     * The primary face and baseline are resolved by the same paragraph engine as Label.
     */
    using Numbers = Detail::TableNumbers;

    /**
     * @brief Reusable text drawing state for short numeric cells.
     */
    Numbers numbers_;

    using Rounded = Detail::TableRounded;

    /**
     * @brief Cached horizontal scrollbar thumb geometry.
     */
    Rounded thumb_x_;

    /**
     * @brief Cached vertical scrollbar thumb geometry.
     */
    Rounded thumb_y_;

    /**
     * @brief Rounded outline tracking the active cell.
     */
    Rounded focus_ring_;

    using Text = Detail::TableText;

    using Cache = Detail::TableCache;

    using Colors = Detail::TableColors;

    /**
     * @brief Current palette for headers, cells and scrollbars.
     */
    Colors colors_;

#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    /**
     * @brief Tree used by the table impl.
     */
    TreeTableView* tree_ = nullptr;

    /**
     * @brief Horizontal offset per hierarchy level in logical pixels.
     */
    float indent_ = 16;

    /**
     * @brief Whether the tree reserves space for row icons.
     */
    bool icons_ = true;

    /**
     * @brief Locate the leading edge of the tree disclosure control.
     * @param node Node being processed in the hierarchy.
     * @return Horizontal origin of the disclosure control.
     */
    float DisclosureLeft(const TreeNode& node) const noexcept;

    /**
     * @brief Compute the label origin after indentation and leading marks.
     * @param node Node being processed in the hierarchy.
     * @return Start position for the indented node label.
     */
    float TreeTextStart(const TreeNode& node) const noexcept;

    using OutlineSlot = Detail::TableOutlineSlot;

    /**
     * @brief Reusable vector paths for tree row symbols.
     */
    std::vector<OutlineSlot> outlines_;

    /**
     * @brief Draw hierarchy guides and the disclosure mark for a visible tree cell.
     * @param top Top.
     * @param bottom Bottom.
     * @param slot Slot within the current collection.
     */
    void PaintNode(SkCanvas&, const TreeNode&, float top, float bottom, std::size_t slot);
#endif
    /**
     * @brief Row model queried only for cells entering the viewport.
     */
    std::shared_ptr<DataModel> data_;

    /**
     * @brief Subscription that invalidates cached rows when the model changes.
     */
    Observation observer_;

    /**
     * @brief Visible column definitions in display order.
     */
    std::vector<Column> columns_;

    /**
     * @brief Prefix sums used to locate a column without scanning the entire row.
     */
    Detail::ListRowHeights widths_;

    /**
     * @brief Retained text and drawing state for active columns.
     */
    std::vector<std::unique_ptr<Cache>> cache_;

    /**
     * @brief Detached cache entries available for reuse after scrolling.
     */
    std::vector<std::unique_ptr<Cache>> spare_;

    /**
     * @brief Frozen and scrolling ranges used by painting and hit testing.
     */
    Viewport visible_{};

    /**
     * @brief Cached used by the table impl.
     */
    Viewport cached_{};

    /**
     * @brief Leading columns that remain fixed while the other columns scroll.
     */
    std::size_t frozen_ = 0;

    /**
     * @brief Column of the active keyboard cell.
     */
    std::size_t current_ = 0;

    /**
     * @brief Column from which range extension starts.
     */
    std::size_t anchor_ = 0;

    /**
     * @brief Logical height shared by all body rows.
     */
    float row_height_ = 34;

    /**
     * @brief Height reserved for column labels in logical pixels.
     */
    float header_height_ = 36;

    /**
     * @brief Body text size in logical pixels.
     */
    float font_size_ = 13;

    /**
     * @brief Horizontal extent used for layout and drawing.
     */
    float width_ = 0;

    /**
     * @brief Vertical extent used for layout and drawing.
     */
    float height_ = 0;

    /**
     * @brief Viewport height available below the heading.
     */
    float body_ = 0;

    /**
     * @brief Horizontal space reserved for frozen columns.
     */
    float pin_ = 0;

    /**
     * @brief Horizontal scroll offset excluding the frozen region.
     */
    double x_ = 0;

    /**
     * @brief Vertical scroll offset from the first row.
     */
    double y_ = 0;

    /**
     * @brief Maximum valid horizontal scroll offset.
     */
    double limit_x_ = 0;

    /**
     * @brief Maximum valid vertical scroll offset.
     */
    double limit_y_ = 0;

    /**
     * @brief True when horizontal positions must be mirrored for right-to-left layout.
     */
    bool rtl_ = false;

    /**
     * @brief Whether content requires the vertical scrollbar.
     */
    bool vertical_ = false;

    /**
     * @brief Whether content requires the horizontal scrollbar.
     */
    bool horizontal_ = false;

    /**
     * @brief Whether the table owns keyboard focus.
     */
    bool focus_ = false;

    /**
     * @brief Guards model callbacks while fetching cell contents.
     */
    bool reading_ = false;

    /**
     * @brief Guards against nested row selection notifications.
     */
    bool selecting_ = false;

    /**
     * @brief Whether the current content can be modified by the user.
     */
    bool editable_ = false;

    /**
     * @brief Whether header activation can request sorting.
     */
    bool sortable_ = false;

    /**
     * @brief Whether header dividers accept resize gestures.
     */
    bool resizable_ = true;

    /**
     * @brief Whether to paint separators between cells.
     */
    bool grid_ = false;

    /**
     * @brief Version used to distinguish the latest update from stale work.
     */
    std::uint64_t generation_ = 1;

    /**
     * @brief Sequence number for rejecting obsolete clipboard replies.
     */
    std::uint64_t paste_ = 0;

    /**
     * @brief Current sort indicator for column headers.
     */
    std::optional<Sort> sort_;

    /**
     * @brief Row identity highlighted by the pointer.
     */
    std::optional<RowId> hover_;

    /**
     * @brief Previous row identity retained for interaction updates.
     */
    std::optional<RowId> previous_;

    /**
     * @brief Horizontal scroll velocity and easing state.
     */
    Detail::ScrollMotion motion_x_;

    /**
     * @brief Vertical scroll velocity and easing state.
     */
    Detail::ScrollMotion motion_y_;

    /**
     * @brief Live text field temporarily positioned over the edited cell.
     */
    std::shared_ptr<Editor> editor_;

    /**
     * @brief Cell whose value is currently being edited.
     */
    std::optional<Cell> editing_;

    /**
     * @brief Diagnostic text retained after an unsuccessful operation.
     */
    std::string error_;

    /**
     * @brief True while the edit callback is running, preventing recursive submission.
     */
    bool submitting_ = false;

    /**
     * @brief Active table interaction tracked until pointer release.
     */
    enum class Drag {
        /**
         * @brief None drag for the table impl.
         */
        NONE,

        /**
         * @brief X drag for the table impl.
         */
        X,

        /**
         * @brief Y drag for the table impl.
         */
        Y,

        /**
         * @brief Resize drag for the table impl.
         */
        RESIZE,

        /**
         * @brief Header drag for the table impl.
         */
        HEADER,

        /**
         * @brief Range drag for the table impl.
         */
        RANGE
    };

    /**
     * @brief Gesture tracked until the captured pointer is released.
     */
    Drag drag_ = Drag::NONE;

    /**
     * @brief Column where the current press began.
     */
    std::size_t pressed_ = 0;

    /**
     * @brief Pointer coordinate captured at drag start.
     */
    float origin_ = 0;

    /**
     * @brief Column width before the current resize gesture.
     */
    float start_width_ = 0;

    /**
     * @brief Distance from the pointer to the thumb origin when grabbed.
     */
    float grab_ = 0;

    /**
     * @brief Last local pointer position used for drag tracking.
     */
    SkPoint pointer_{};

    /**
     * @brief Time of the last motion update.
     */
    std::optional<Window::Clock::time_point> tick_;

    /**
     * @brief Cell used to recognize a subsequent double click.
     */
    std::optional<Cell> last_click_;

    /**
     * @brief Timestamp used to distinguish a double click.
     */
    Window::Clock::time_point click_time_{};

    /**
     * @brief Placeholder shown when there are no rows.
     */
    std::string empty_;

    /**
     * @brief Exclusively owned empty label released with the table impl.
     */
    std::unique_ptr<Text> empty_label_;

    /**
     * @brief Count the rows used to lay out the table.
     * @return Number of entries in the current collection.
     */
    std::size_t Count() const noexcept {
        return data_ ? data_->Count() : 0;
    }

    /**
     * @brief Compute the row origin before applying the scroll offset.
     * @param row Zero-based row position.
     * @return Vertical origin in content coordinates.
     */
    double Top(std::size_t row) const noexcept {
        return static_cast<double>(row) * row_height_;
    }

    /**
     * @brief Compute the horizontal origin of a table column.
     * @param col Zero-based column position.
     * @return Horizontal origin in content coordinates.
     */
    double Left(std::size_t col) const noexcept {
        return col ? widths_.GetTop(col) : 0.;
    }

    /**
     * @brief Resolve the column boundary in the current coordinate space.
     * @param col Zero-based column position.
     * @return Column boundary after accounting for horizontal scrolling.
     */
    float Edge(std::size_t col) const noexcept {
        return static_cast<float>(Left(col) - (col < visible_.frozen_ ? 0. : x_));
    }

    /**
     * @brief Mirror a horizontal coordinate when laying out right to left.
     * @param px Horizontal position in local coordinates.
     * @return Horizontal coordinate in the physical layout direction.
     */
    float Axis(float px) const noexcept {
        return rtl_ ? width_ - px : px;
    }

    /**
     * @brief Map logical rectangle edges to the active text direction.
     * @param l Logical left edge.
     * @param t Top edge.
     * @param r Logical right edge.
     * @param b Bottom edge.
     * @return Rectangle after mapping logical edges to the active layout direction.
     */
    SkRect Rect(float l, float t, float r, float b) const noexcept {
        return rtl_ ? SkRect::MakeLTRB(width_ - r, t, width_ - l, b) : SkRect::MakeLTRB(l, t, r, b);
    }

    /**
     * @brief Check a cell against the current row and column limits.
     * @param cell Row identity and column position.
     * @return True if both the row and column are present.
     */
    bool Valid(Cell cell) const noexcept {
        return data_ && cell.column_ < columns_.size() && data_->IndexOf(cell.id_).has_value();
    }

    /**
     * @brief Test whether a column is frozen or inside the visible range.
     * @param view Visible column ranges.
     * @param c Zero-based column index.
     * @return True if the column is visible or frozen.
     */
    static bool Contains(const Viewport& view, std::size_t c) noexcept {
        return c < view.frozen_ || (c >= view.first_column_ && c < view.end_column_);
    }

    /**
     * @brief Visit frozen columns followed by the visible scrollable columns.
     * @param view Visible column ranges.
     * @param f Callback invoked with each visible column index.
     */
    template <class F>
    static void Each(const Viewport& view, F&& f) {
        for (std::size_t c = 0; c < view.frozen_; ++c) {
            f(c);
        }
        for (auto c = view.first_column_; c < view.end_column_; ++c) {
            f(c);
        }
    }

    /**
     * @brief Locate the table column under a local horizontal coordinate.
     * @param px Horizontal position in local coordinates.
     * @return The matching position, or no value if unavailable.
     */
    std::optional<std::size_t> ColumnAt(float px) const noexcept;

    /**
     * @brief Hit-test a resizable column separator in the header.
     * @param px Horizontal position in local coordinates.
     * @return The matching position, or no value if unavailable.
     */
    std::optional<std::size_t> Divider(float px) const noexcept;

    /**
     * @brief Compute the available track for the specified scrollbar.
     * @param hor True for the horizontal scrollbar, false for the vertical one.
     * @return Bounds of the track in the active coordinate space.
     */
    SkRect Track(bool hor) const noexcept;

    /**
     * @brief Compute the visible scroll thumb bounds from the viewport fraction.
     * @param hor True for the horizontal scrollbar, false for the vertical one.
     * @return Bounds of the thumb in the active coordinate space.
     */
    SkRect Thumb(bool hor) const noexcept;

    /**
     * @brief Reuse the cached labels that still belong to visible cells.
     */
    void Reconcile();

    /**
     * @brief Invalidate cached row identities intersecting a changed interval.
     * @param first First entry in the range.
     * @param count Number of entries in the range.
     */
    void Forget(std::size_t first, std::size_t count);

    /**
     * @brief Derive table geometry from column widths and viewport dimensions.
     */
    void Compute();
};

}

#endif  // XOS_UI_VIEW_CONTROLLER_CONTAINER_TABLE_IMPL_H
