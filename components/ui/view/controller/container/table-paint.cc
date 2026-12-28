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
#include "renderer/text/text-layout.h"
#include "renderer/paint-device-transform.h"

namespace XOS::UI {

void TableView::State::Rounded::Draw(
    SkCanvas&      canvas,
    SkRect         rect,
    float          radius,
    const SkPaint& paint) {
    if (rect.isEmpty()) {
        return;
    }
    if (canvas.recordingContext()) {
        canvas.drawRoundRect(rect, radius, radius, paint);
        return;
    }
    // Keep the exact path at rest. On raster Skia, translating a saved path
    // makes a new transformed copy on every paint, even for a stationary thumb.
    if (rect != rect_) {
        rect_ = rect;
        path_ = SkPath::RRect(SkRRect::MakeRectXY(rect, radius, radius));
    }
    canvas.drawPath(path_, paint);
}

void TableView::State::Numbers::Prepare(float size) {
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

bool TableView::State::Numbers::Draw(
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

TableView::State::Text::Text(bool header) {
    SetTextEllipsis(true);
    if (header) {
        SetAttribute("font-weight", "600");
    }
}

void TableView::State::Text::PaintLine(
    SkCanvas& canvas,
    SkRect    box,
    SkColor   ink,
    float     size,
    bool      rtl) {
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

// A fixed ring per visible column. Sliding by one row only replaces the
// new row. Reuse columns that just scrolled out before creating new ones.
void TableView::State::Reconcile() {
    Each(cached, [&](std::size_t c) {
        if (!Contains(visible, c)) {
            spare.push_back(std::move(cache[c]));
        }
    });
    const auto slots = static_cast<std::size_t>(
        body > 0 ? std::min<double>(Count(), std::ceil(double(body) / row_height) + 1) : 0.);
    Each(visible, [&](std::size_t c) {
        auto& col = cache[c];
        if (!col) {
            if (spare.empty()) {
                col = std::make_unique<Cache>();
            } else {
                col = std::move(spare.back());
                spare.pop_back();
                for (auto& text : col->rows_) {
                    if (text) {
                        text->id_.reset();
                    }
                }
            }
            col->header_.SetText(columns[c].title_);
        }
        if (col->rows_.size() != slots) {
            col->rows_.resize(slots);
        }
    });
    spare.clear();
    cached = visible;
}

void TableView::State::Forget(std::size_t first, std::size_t count) {
    // A slot may still contain a row just outside the viewport.
    Each(cached, [&](std::size_t c) {
        auto& rows = cache[c]->rows_;
        for (auto& text : rows) {
            if (!text || !text->id_) {
                continue;
            }
            const auto row = data ? data->IndexOf(*text->id_) : std::nullopt;
            if (!row || (*row >= first && *row - first < count)) {
                text->id_.reset();
            }
        }
    });
}

std::size_t TableView::GetRealizedCellCount() const noexcept {
    const auto& s     = *state_;
    std::size_t count = 0;
    State::Each(s.cached, [&](std::size_t c) {
        for (const auto& row : s.cache[c]->rows_) {
            count += bool(row);
        }
    });
    return count;
}

// Both axes use the shared vertical thumb math. The horizontal track
// is transposed before mapping from leading-edge to physical coordinates.
SkRect TableView::State::Track(bool hor) const noexcept {
    return hor ? SkRect::MakeXYWH(
                     height - gutter, pin, gutter, width - (vertical ? gutter : 0.f) - pin)
               : SkRect::MakeXYWH(width - gutter, header_height, gutter, body);
}

SkRect TableView::State::Thumb(bool hor) const noexcept {
    auto track = Track(hor);
    return Detail::GetScrollThumb(
        track, (hor ? limit_x : limit_y) + track.height(), track.height(), hor ? x : y);
}

void TableView::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    auto& s = *state_;
    if (s.reading || bounds.isEmpty()) {
        return;
    }
    s.reading = true;
    const Common::ScopeExit release([&]() noexcept { s.reading = false; });
    s.Reconcile();
    const auto& theme = s.colors;
    const auto& v     = s.visible;
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (s.tree) {
        // Keep a geometry cache only on direct raster canvases. peekPixels
        // queries the address of the existing CPU storage without copying it.
        SkPixmap   cpu;
        const bool raster = State::Contains(v, 0) && !canvas.recordingContext() &&
                            !Detail::PaintDeviceTransform::IsRecording(canvas) &&
                            canvas.getLocalToDeviceAs3x3().isScaleTranslate() &&
                            canvas.peekPixels(&cpu);
        s.outlines.resize(raster ? v.end_row_ - v.first_row_ : 0);
    }
#endif
    const auto active = GetCurrentCell();
    const bool showFocus = GetStates().Has(ElementState::FOCUS) && HasActiveWindow();
    // Resolve ties at half pixels once for the grid, selection and clips.
    // Raster and GPU backends can otherwise disagree about which row owns a pixel.
    const Detail::DevicePixelGrid grid(canvas);
    const float                   lineX = grid.Width(), lineY = grid.Height();
    const float                   edge   = s.width - (s.vertical ? State::gutter : 0.f);
    const float                   bottom = s.header_height + s.body;
    SkPaint                       paint;
    auto                          fill = [&](SkRect rect, SkColor color) {
        if (rect.isEmpty()) {
            return;
        }
        paint.setColor(color);
        canvas.drawRect(grid.Snap(rect), paint);
    };
    if (s.header_height > 0) {
        fill(s.Rect(0, 0, s.width, s.header_height), theme.header);
        fill(s.Rect(0, s.header_height - lineY, s.width, s.header_height), theme.line);
    }
    const auto topOf = [&](std::size_t r) {
        return static_cast<float>(s.Top(r) - s.y) + s.header_height;
    };
    if (!s.Count() && !s.empty.empty()) {
        if (!s.empty_label) {
            s.empty_label = std::make_unique<State::Text>(false);
            s.empty_label->SetAttribute("text-align", "center");
        }
        s.empty_label->SetText(s.empty);
        s.empty_label->PaintLine(
            canvas,
            s.Rect(10, s.header_height, edge - 10, bottom),
            theme.secondary,
            s.font_size,
            false);
    }
    State::Each(v, [&](std::size_t c) {
        SkAutoCanvasRestore column(&canvas, true);
        const float         left  = s.Edge(c);
        const float         right = left + s.columns[c].width_;
        const float         first = std::max(c < v.frozen_ ? 0.f : s.pin, left);
        const float         end   = std::min(right, edge);
        if (first >= end || canvas.quickReject(s.Rect(first, 0, end, bottom))) {
            return;
        }
        canvas.clipRect(grid.Snap(s.Rect(first, 0, end, bottom)));
        auto& col = *s.cache[c];
        if (s.header_height > 0) {
            const bool sorted = s.sort && s.sort->column_ == c;
            col.header_.PaintLine(
                canvas,
                s.Rect(left + 11, 0, right - (sorted ? 25.f : 10.f), s.header_height),
                sorted ? theme.accent : theme.secondary,
                std::max(10.f, s.font_size - 1),
                s.rtl);
            if (sorted) {
                const float mid = s.header_height * .5f;
                const float d   = s.sort->descending_ ? 1.75f : -1.75f;
                SkPaint     arrow;
                arrow.setAntiAlias(true);
                arrow.setColor(theme.accent);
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
            if (c + 1 < s.columns.size()) {
                fill(s.Rect(right - lineX, 10, right, s.header_height - 10), theme.line);
            }
        }
        canvas.clipRect(grid.Snap(s.Rect(first, s.header_height, end, bottom)));
        for (auto r = v.first_row_; r < v.end_row_; ++r) {
            const float top  = topOf(r);
            const float base = topOf(r + 1);
            const auto  rect = s.Rect(left, top, right, base);
            if (canvas.quickReject(rect)) {
                continue;
            }
            const auto id = *s.data->IdAt(r);
            const Cell cell{id, c};
            const bool selected = IsCellSelected(cell);
            if (selected) {
                fill(rect, theme.highlight);
            } else if (s.hover == id) {
                fill(rect, theme.hover);
            }
            auto& text = col.rows_[r % col.rows_.size()];
            if (!text) {
                text = std::make_unique<State::Text>(false);
            }
            if (text->id_ != id) {
                text->SetText(s.data->TextAt(r, c));
                text->id_ = id;
            }
            float   start = left + 11;
            SkColor ink   = theme.ink;
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
            if (s.data->IsHierarchical()) {
                const auto node = *s.data->GetNode(id);
                if (!node.enabled_)
                    ink = theme.secondary;
                if (s.tree && !c) {
                    s.PaintNode(canvas, node, top, base, r - v.first_row_);
                    start = s.TreeTextStart(node);
                }
            }
#endif
            const auto box = s.Rect(start, top, right - 9, base);
            if (s.editing != cell && !box.isEmpty() &&
                !s.numbers.Draw(canvas, text->GetText(), box, ink, s.font_size, s.rtl)) {
                text->PaintLine(canvas, box, ink, s.font_size, s.rtl);
            }
            fill(s.Rect(left, base - lineY, right, base), theme.line);
            if (s.grid) {
                fill(s.Rect(right - lineX, top, right, base), theme.line);
            }
            if (showFocus && active == cell) {
                SkPaint ring;
                ring.setColor(theme.accent);
                ring.setAntiAlias(true);
                ring.setStyle(SkPaint::kStroke_Style);
                ring.setStrokeWidth(1.5f);
                s.focus_ring.Draw(canvas, rect.makeInset(.9f, .9f), 4, ring);
            }
        }
    });
    if (s.pin > 0 && s.horizontal) {
        fill(s.Rect(s.pin - lineX, 0, s.pin, bottom), theme.line);
    }
    for (bool hor : {false, true}) {
        if (!(hor ? s.horizontal : s.vertical)) {
            continue;
        }
        auto t = s.Thumb(hor);
        if (t.isEmpty()) {
            continue;
        }
        t.inset(2, 1);
        auto rect = hor ? s.Rect(t.top(), t.left(), t.bottom(), t.right())
                        : s.Rect(t.left(), t.top(), t.right(), t.bottom());
        // At a million rows, consecutive offsets are often a small fraction of
        // a device pixel. Keep the painted thumb steady until a full pixel changes.
        const auto pixel = grid.Snap(rect);
        rect.offsetTo(pixel.left(), pixel.top());
        paint.setAntiAlias(true);
        paint.setColor(theme.thumb);
        (hor ? s.thumb_x : s.thumb_y).Draw(canvas, rect, 3, paint);
    }
}
}
