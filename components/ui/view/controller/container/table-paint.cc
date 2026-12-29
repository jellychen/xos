/**
 * @file table-paint.cc
 * @brief Reuse shaped text, outlines and visible cells when painting a virtual table.
 */

#include "table-impl.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkRRect.h"
#include "include/core/SkTypeface.h"
#include "modules/skparagraph/include/FontCollection.h"
#include "modules/skparagraph/include/Paragraph.h"
#include "modules/skparagraph/include/ParagraphBuilder.h"
#include "modules/skunicode/include/SkUnicode.h"
#include "../../../renderer/text/text-layout.h"
#include "../../../renderer/paint-device-transform.h"

namespace XOS::UI {

/**
 * @brief Render the prepared table decoration into the target canvas.
 * @param canvas Canvas borrowed for the drawing operation.
 * @param rect Rectangle in local coordinates.
 * @param radius Corner radius in local units.
 * @param paint Paint parameters for drawing.
 */
void Detail::TableRounded::Draw(SkCanvas& canvas, SkRect rect, float radius, const SkPaint& paint) {
    if (rect.isEmpty()) {
        return;
    }
    if (canvas.recordingContext()) {
        canvas.drawRoundRect(rect, radius, radius, paint);
        return;
    }

    /*
     * Keep the exact path at rest. On raster Skia, translating a saved path
     * makes a new transformed copy on every paint, even for a stationary thumb.
     */
    if (rect != rect_) {
        rect_ = rect;
        path_ = SkPath::RRect(SkRRect::MakeRectXY(rect, radius, radius));
    }
    canvas.drawPath(path_, paint);
}

/**
 * @brief Prepare reusable drawing data for table text.
 * @param size Requested dimensions.
 */
void Detail::TableNumbers::Prepare(float size) {
    ready_ = false;
    size_  = size;
    skia::textlayout::TextStyle text;
    text.setFontSize(size);
    skia::textlayout::ParagraphStyle style;
    style.setTextStyle(text);
    auto builder = skia::textlayout::ParagraphBuilder::make(
        style, Detail::GetTextFonts(), Detail::GetTextUnicode());
    if (!builder) {
        return;
    }
    constexpr std::string_view sample = "0123456789 -+.,:/%";
    builder->addText(sample.data(), sample.size());
    auto paragraph = builder->Build();
    if (!paragraph) {
        return;
    }
    paragraph->layout(4096);
    paragraph->extendedVisit([&](int, const auto* run) {
        if (!run || static_cast<std::size_t>(run->count) != sample.size()) {
            return;
        }
        for (int i = 0; i < run->count; ++i) {
            if (!run->glyphs[i]) {
                return;
            }
        }
        font_     = run->font;
        baseline_ = run->origin.y() + run->positions[0].y() - paragraph->getHeight() * .5f;
        ready_    = true;
    });
}

/**
 * @brief Render the prepared table decoration into the target canvas.
 * @param canvas Canvas borrowed for the drawing operation.
 * @param value New property value.
 * @param box Box.
 * @param ink Foreground color for drawing.
 * @param size Requested dimensions.
 * @param rtl Whether content flows from right to left.
 * @return True if the operation succeeds.
 */
bool Detail::TableNumbers::Draw(
    SkCanvas&        canvas,
    std::string_view value,
    SkRect           box,
    SkColor          ink,
    float            size,
    bool             rtl) {
    if (value.empty() || value.size() > 32 || box.height() < size * 1.5f) {
        return false;
    }
    bool digit = false;
    for (char ch : value) {
        if (ch >= '0' && ch <= '9') {
            digit = true;
        } else if (std::string_view("-+.,:/% ").find(ch) == std::string_view::npos) {
            return false;
        }
    }
    if (!digit) {
        return false;
    }
    if (size_ != size) {
        Prepare(size);
    }
    if (!ready_) {
        return false;
    }
    const auto w = font_.measureText(value.data(), value.size(), SkTextEncoding::kUTF8);
    if (w > box.width()) {
        return false;
    }
    SkPaint paint;
    paint.setColor(ink);
    canvas.drawSimpleText(
        value.data(),
        value.size(),
        SkTextEncoding::kUTF8,
        rtl ? box.right() - w : box.left(),
        box.centerY() + baseline_,
        font_,
        paint);
    return true;
}

/**
 * @brief Initialize the table text with the supplied header.
 * @param header Header.
 */
Detail::TableText::TableText(bool header) {
    SetTextEllipsis(true);
    if (header) {
        SetAttribute("font-weight", "600");
    }
}

/**
 * @brief Paint a single shaped label within the provided cell bounds.
 * @param canvas Canvas borrowed for the drawing operation.
 * @param box Box.
 * @param ink Foreground color for drawing.
 * @param size Requested dimensions.
 * @param rtl Whether content flows from right to left.
 */
void Detail::TableText::PaintLine(SkCanvas& canvas, SkRect box, SkColor ink, float size, bool rtl) {
    if (box.isEmpty()) {
        return;
    }
    if (rtl_ != rtl) {
        rtl_ = rtl;
        SetAttribute("text-align", rtl ? "right" : "left");
    }
    SetFontSize(size);
    SetTextColor(ink);
    SkAutoCanvasRestore save(&canvas, true);
    canvas.clipRect(box);
    DrawText(canvas, box, false);
}

/**
 * @brief A fixed ring per visible column. Sliding by one row only replaces the
 * new row. Reuse columns that just scrolled out before creating new ones.
 */
void TableView::State::Reconcile() {
    Each(cached_, [&](std::size_t c) {
        if (!Contains(visible_, c)) {
            spare_.push_back(std::move(cache_[c]));
        }
    });
    const auto slots = static_cast<std::size_t>(
        body_ > 0 ? std::min<double>(Count(), std::ceil(double(body_) / row_height_) + 1) : 0.);
    Each(visible_, [&](std::size_t c) {
        auto& col = cache_[c];
        if (!col) {
            if (spare_.empty()) {
                col = std::make_unique<Cache>();
            } else {
                col = std::move(spare_.back());
                spare_.pop_back();
                for (auto& text : col->rows_) {
                    if (text) {
                        text->id_.reset();
                    }
                }
            }
            col->header_.SetText(columns_[c].title_);
        }
        if (col->rows_.size() != slots) {
            col->rows_.resize(slots);
        }
    });
    spare_.clear();
    cached_ = visible_;
}

/**
 * @brief Invalidate cached row identities intersecting a changed interval.
 * @param first First entry in the range.
 * @param count Number of entries in the range.
 */
void TableView::State::Forget(std::size_t first, std::size_t count) {
    /*
     * A slot may still contain a row just outside the viewport.
     */
    Each(cached_, [&](std::size_t c) {
        auto& rows = cache_[c]->rows_;
        for (auto& text : rows) {
            if (!text || !text->id_) {
                continue;
            }
            const auto row = data_ ? data_->IndexOf(*text->id_) : std::nullopt;
            if (!row || (*row >= first && *row - first < count)) {
                text->id_.reset();
            }
        }
    });
}

/**
 * @brief Count retained table cells used for the current visible ranges.
 * @return Number of cell views currently retained.
 */
std::size_t TableView::GetRealizedCellCount() const noexcept {
    const auto& s     = *state_;
    std::size_t count = 0;
    State::Each(s.cached_, [&](std::size_t c) {
        for (const auto& row : s.cache_[c]->rows_) {
            count += bool(row);
        }
    });
    return count;
}

/**
 * @brief Both axes use the shared vertical thumb math. The horizontal track
 * is transposed before mapping from leading-edge to physical coordinates.
 * @param hor True for the horizontal scrollbar, false for the vertical one.
 * @return Bounds of the track in the active coordinate space.
 */
SkRect TableView::State::Track(bool hor) const noexcept {
    return hor ? SkRect::MakeXYWH(
                     height_ - gutter_, pin_, gutter_, width_ - (vertical_ ? gutter_ : 0.f) - pin_)
               : SkRect::MakeXYWH(width_ - gutter_, header_height_, gutter_, body_);
}

/**
 * @brief Compute the visible scroll thumb bounds from the viewport fraction.
 * @param hor True for the horizontal scrollbar, false for the vertical one.
 * @return Bounds of the thumb in the active coordinate space.
 */
SkRect TableView::State::Thumb(bool hor) const noexcept {
    auto track = Track(hor);
    return Detail::GetScrollThumb(
        track, (hor ? limit_x_ : limit_y_) + track.height(), track.height(), hor ? x_ : y_);
}

/**
 * @brief Paint the visible content in local coordinates using the current interaction state.
 * @param canvas Canvas borrowed for the drawing operation.
 * @param bounds Rectangle delimiting the operation.
 */
void TableView::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    auto& s = *state_;
    if (s.reading_ || bounds.isEmpty()) {
        return;
    }
    s.reading_ = true;
    const Common::ScopeExit release([&]() noexcept { s.reading_ = false; });
    s.Reconcile();
    const auto& theme = s.colors_;
    const auto& v     = s.visible_;
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (s.tree_) {
        /*
         * Keep a geometry cache only on direct raster canvases. peekPixels
         * queries the address of the existing CPU storage without copying it.
         */
        SkPixmap   cpu;
        const bool raster = State::Contains(v, 0) && !canvas.recordingContext() &&
                            !Detail::PaintDeviceTransform::IsRecording(canvas) &&
                            canvas.getLocalToDeviceAs3x3().isScaleTranslate() &&
                            canvas.peekPixels(&cpu);
        s.outlines_.resize(raster ? v.end_row_ - v.first_row_ : 0);
    }
#endif
    const auto active    = GetCurrentCell();
    const bool showFocus = GetStates().Has(ElementState::FOCUS) && HasActiveWindow();

    /*
     * Resolve ties at half pixels once for the grid, selection and clips.
     * Raster and GPU backends can otherwise disagree about which row owns a pixel.
     */
    const Detail::DevicePixelGrid grid(canvas);
    const float                   lineX = grid.Width(), lineY = grid.Height();
    const float                   edge   = s.width_ - (s.vertical_ ? State::gutter_ : 0.f);
    const float                   bottom = s.header_height_ + s.body_;
    SkPaint                       paint;
    auto                          fill = [&](SkRect rect, SkColor color) {
        if (rect.isEmpty()) {
            return;
        }
        paint.setColor(color);
        canvas.drawRect(grid.Snap(rect), paint);
    };
    if (s.header_height_ > 0) {
        fill(s.Rect(0, 0, s.width_, s.header_height_), theme.header_);
        fill(s.Rect(0, s.header_height_ - lineY, s.width_, s.header_height_), theme.line_);
    }
    const auto topOf = [&](std::size_t r) {
        return static_cast<float>(s.Top(r) - s.y_) + s.header_height_;
    };
    if (!s.Count() && !s.empty_.empty()) {
        if (!s.empty_label_) {
            s.empty_label_ = std::make_unique<State::Text>(false);
            s.empty_label_->SetAttribute("text-align", "center");
        }
        s.empty_label_->SetText(s.empty_);
        s.empty_label_->PaintLine(
            canvas,
            s.Rect(10, s.header_height_, edge - 10, bottom),
            theme.secondary_,
            s.font_size_,
            false);
    }
    State::Each(v, [&](std::size_t c) {
        SkAutoCanvasRestore column(&canvas, true);
        const float         left  = s.Edge(c);
        const float         right = left + s.columns_[c].width_;
        const float         first = std::max(c < v.frozen_ ? 0.f : s.pin_, left);
        const float         end   = std::min(right, edge);
        if (first >= end || canvas.quickReject(s.Rect(first, 0, end, bottom))) {
            return;
        }
        canvas.clipRect(grid.Snap(s.Rect(first, 0, end, bottom)));
        auto& col = *s.cache_[c];
        if (s.header_height_ > 0) {
            const bool sorted = s.sort_ && s.sort_->column_ == c;
            col.header_.PaintLine(
                canvas,
                s.Rect(left + 11, 0, right - (sorted ? 25.f : 10.f), s.header_height_),
                sorted ? theme.accent_ : theme.secondary_,
                std::max(10.f, s.font_size_ - 1),
                s.rtl_);
            if (sorted) {
                const float mid = s.header_height_ * .5f;
                const float d   = s.sort_->descending_ ? 1.75f : -1.75f;
                SkPaint     arrow;
                arrow.setAntiAlias(true);
                arrow.setColor(theme.accent_);
                arrow.setStrokeWidth(1.5f);
                arrow.setStrokeCap(SkPaint::kRound_Cap);
                for (float sign : {-1.f, 1.f}) {
                    canvas.drawLine(
                        s.Axis(right - 13 + sign * 3.5f),
                        mid - d,
                        s.Axis(right - 13),
                        mid + d,
                        arrow);
                }
            }
            if (c + 1 < s.columns_.size()) {
                fill(s.Rect(right - lineX, 10, right, s.header_height_ - 10), theme.line_);
            }
        }
        canvas.clipRect(grid.Snap(s.Rect(first, s.header_height_, end, bottom)));
        for (auto r = v.first_row_; r < v.end_row_; ++r) {
            const float top  = topOf(r);
            const float base = topOf(r + 1);
            const auto  rect = s.Rect(left, top, right, base);
            if (canvas.quickReject(rect)) {
                continue;
            }
            const auto id = *s.data_->IdAt(r);
            const Cell cell{id, c};
            const bool selected = IsCellSelected(cell);
            if (selected) {
                fill(rect, theme.highlight_);
            } else if (s.hover_ == id) {
                fill(rect, theme.hover_);
            }
            auto& text = col.rows_[r % col.rows_.size()];
            if (!text) {
                text = std::make_unique<State::Text>(false);
            }
            if (text->id_ != id) {
                text->SetText(s.data_->TextAt(r, c));
                text->id_ = id;
            }
            float   start = left + 11;
            SkColor ink   = theme.ink_;
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
            if (s.data_->IsHierarchical()) {
                const auto node = *s.data_->GetNode(id);
                if (!node.enabled_)
                    ink = theme.secondary_;
                if (s.tree_ && !c) {
                    s.PaintNode(canvas, node, top, base, r - v.first_row_);
                    start = s.TreeTextStart(node);
                }
            }
#endif
            const auto box = s.Rect(start, top, right - 9, base);
            if (s.editing_ != cell && !box.isEmpty() &&
                !s.numbers_.Draw(canvas, text->GetText(), box, ink, s.font_size_, s.rtl_)) {
                text->PaintLine(canvas, box, ink, s.font_size_, s.rtl_);
            }
            fill(s.Rect(left, base - lineY, right, base), theme.line_);
            if (s.grid_) {
                fill(s.Rect(right - lineX, top, right, base), theme.line_);
            }
            if (showFocus && active == cell) {
                SkPaint ring;
                ring.setColor(theme.accent_);
                ring.setAntiAlias(true);
                ring.setStyle(SkPaint::kStroke_Style);
                ring.setStrokeWidth(1.5f);
                s.focus_ring_.Draw(canvas, rect.makeInset(.9f, .9f), 4, ring);
            }
        }
    });
    if (s.pin_ > 0 && s.horizontal_) {
        fill(s.Rect(s.pin_ - lineX, 0, s.pin_, bottom), theme.line_);
    }
    for (bool hor : {false, true}) {
        if (!(hor ? s.horizontal_ : s.vertical_)) {
            continue;
        }
        auto t = s.Thumb(hor);
        if (t.isEmpty()) {
            continue;
        }
        t.inset(2, 1);
        auto rect = hor ? s.Rect(t.top(), t.left(), t.bottom(), t.right())
                        : s.Rect(t.left(), t.top(), t.right(), t.bottom());

        /*
         * At a million rows, consecutive offsets are often a small fraction of
         * a device pixel. Keep the painted thumb steady until a full pixel changes.
         */
        const auto pixel = grid.Snap(rect);
        rect.offsetTo(pixel.left(), pixel.top());
        paint.setAntiAlias(true);
        paint.setColor(theme.thumb_);
        (hor ? s.thumb_x_ : s.thumb_y_).Draw(canvas, rect, 3, paint);
    }
}
}
