#pragma once

#include "table-view.h"
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
#include "tree-table-view.h"
#endif
#include "include/core/SkPath.h"
#include "list-row-heights.h"
#include "scroll-motion.h"
#include "view/controller/basic/label.h"
#include "view/controller/basic/scroll-bar.h"
#include "view/controller/basic/text-field.h"
#include "view/attr/attributes.h"
#include "common/functional/scope-exit.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::UI {

// The live editor is the only child. Text, geometry and hit testing are independent
// of the recycled cells. Every scan over the cache visits the two visible ranges.
struct TableView::State {
    static constexpr float       min_width = 44, max_width = 32767, gutter = 11;
    static constexpr std::size_t max_transfer_cells = 100000, max_transfer_bytes = 8 * 1024 * 1024;

    // Only short numeric runs with complete font coverage bypass paragraph layout.
    // The primary face and baseline are resolved by the same paragraph engine as Label.
    struct Numbers {
        float  size_ = 0, baseline_ = 0;
        SkFont font_;
        bool   ready_ = false;
        void   Prepare(float size);
        bool   Draw(
            SkCanvas&        canvas,
            std::string_view value,
            SkRect           box,
            SkColor          ink,
            float            size,
            bool             rtl);
    } numbers;

    struct Rounded {
        SkRect rect_ = SkRect::MakeEmpty();
        SkPath path_;
        void   Draw(SkCanvas& canvas, SkRect rect, float radius, const SkPaint& paint);
    } thumb_x, thumb_y, focus_ring;

    struct Text final : Label {
        explicit Text(bool header);
        void PaintLine(SkCanvas& canvas, SkRect box, SkColor ink, float size, bool rtl);
        std::optional<RowId> id_;
        bool                 rtl_ = false;
    };

    struct Cache {
        Text                               header_{true};
        std::vector<std::unique_ptr<Text>> rows_;
    };

    struct Colors {
        SkColor ink = 0xff21242b, header = 0xfff5f6f8, secondary = 0xff555b68;
        SkColor line = 0xffdedfe6, hover = 0xfff1f3f6, highlight = 0xffdceaff;
        SkColor accent = 0xff2468ef, thumb = 0x88657082;
    } colors;

#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    TreeTableView* tree   = nullptr;
    float          indent = 16;
    bool           icons  = true;
    float          DisclosureLeft(const TreeNode& node) const noexcept;
    float          TreeTextStart(const TreeNode& node) const noexcept;

    struct OutlineSlot {
        struct Shape {
            const SkPath* source    = nullptr;
            SkMatrix      transform = SkMatrix::I();
            SkPath        path;
        } arrow, fill, icon;
    };

    std::vector<OutlineSlot> outlines;
    void PaintNode(SkCanvas&, const TreeNode&, float top, float bottom, std::size_t slot);
#endif
    std::shared_ptr<DataModel>          data;
    Observation                         observer;
    std::vector<Column>                 columns;
    Detail::ListRowHeights              widths;
    std::vector<std::unique_ptr<Cache>> cache;
    std::vector<std::unique_ptr<Cache>> spare;
    Viewport                            visible{}, cached{};
    std::size_t                         frozen = 0, current = 0, anchor = 0;
    float                               row_height = 34, header_height = 36, font_size = 13;
    float                               width = 0, height = 0, body = 0, pin = 0;
    double                              x = 0, y = 0, limit_x = 0, limit_y = 0;
    bool                                rtl = false, vertical = false, horizontal = false;
    bool focus = false, reading = false, selecting = false, editable = false, sortable = false;
    bool resizable = true, grid = false;
    std::uint64_t           generation = 1, paste = 0;
    std::optional<Sort>     sort;
    std::optional<RowId>    hover, previous;
    Detail::ScrollMotion    motion_x, motion_y;
    std::shared_ptr<Editor> editor;
    std::optional<Cell>     editing;
    std::string             error;
    bool                    submitting = false;
    enum class Drag {
        NONE,
        X,
        Y,
        RESIZE,
        HEADER,
        RANGE
    };
    Drag                                     drag    = Drag::NONE;
    std::size_t                              pressed = 0;
    float                                    origin = 0, start_width = 0, grab = 0;
    SkPoint                                  pointer{};
    std::optional<Window::Clock::time_point> tick;
    std::optional<Cell>                      last_click;
    Window::Clock::time_point                click_time{};
    std::string                              empty;
    std::unique_ptr<Text>                    empty_label;

    std::size_t Count() const noexcept {
        return data ? data->Count() : 0;
    }

    double Top(std::size_t row) const noexcept {
        return static_cast<double>(row) * row_height;
    }

    double Left(std::size_t col) const noexcept {
        return col ? widths.GetTop(col) : 0.;
    }

    float Edge(std::size_t col) const noexcept {
        return static_cast<float>(Left(col) - (col < visible.frozen_ ? 0. : x));
    }

    float Axis(float px) const noexcept {
        return rtl ? width - px : px;
    }

    SkRect Rect(float l, float t, float r, float b) const noexcept {
        return rtl ? SkRect::MakeLTRB(width - r, t, width - l, b) : SkRect::MakeLTRB(l, t, r, b);
    }

    bool Valid(Cell cell) const noexcept {
        return data && cell.column_ < columns.size() && data->IndexOf(cell.id_).has_value();
    }

    static bool Contains(const Viewport& view, std::size_t c) noexcept {
        return c < view.frozen_ || (c >= view.first_column_ && c < view.end_column_);
    }

    template <class F>
    static void Each(const Viewport& view, F&& f) {
        for (std::size_t c = 0; c < view.frozen_; ++c) {
            f(c);
        }
        for (auto c = view.first_column_; c < view.end_column_; ++c) {
            f(c);
        }
    }

    std::optional<std::size_t> ColumnAt(float px) const noexcept;
    std::optional<std::size_t> Divider(float px) const noexcept;
    SkRect                     Track(bool hor) const noexcept;
    SkRect                     Thumb(bool hor) const noexcept;
    void                       Reconcile();
    void                       Forget(std::size_t first, std::size_t count);
    void                       Compute();
};

}
