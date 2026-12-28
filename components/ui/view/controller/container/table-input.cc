#include "table-impl.h"
#include "backend/key-event.h"

namespace XOS::UI {
std::optional<std::size_t> TableView::State::Divider(float px) const noexcept {
    if (!resizable) {
        return {};
    }
    const float u = Axis(px);
    // Look just to the leading side of a separator, including the pinned boundary.
    for (float delta : {0.f, -4.f}) {
        auto c = ColumnAt(Axis(u + delta));
        if (!c) {
            continue;
        }
        const auto end = Edge(*c) + columns[*c].width_;
        if (std::abs(end - u) <= 4 && end <= width - (vertical ? gutter : 0.f)) {
            return c;
        }
    }
    return {};
}

CursorKind TableView::GetDefaultCursorKindAt(SkPoint p, bool captured) const noexcept {
    auto& s = *state_;
    if ((captured && s.drag == State::Drag::RESIZE) ||
        (p.y() < s.header_height && s.Divider(p.x()))) {
        return CursorKind::COL_RESIZE;
    }
    if (p.y() < s.header_height && s.sortable && s.ColumnAt(p.x())) {
        return CursorKind::POINTER;
    }
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (s.tree && !captured) {
        if (auto cell = CellAt(p); cell && !cell->column_ && s.data->IsRowEnabled(cell->id_)) {
            if (auto area = s.tree->GetDisclosureBounds(cell->id_);
                area && area->contains(p.x(), p.y())) {
                return CursorKind::POINTER;
            }
        }
    }
#endif
    return CursorKind::AUTO;
}

void TableView::OnPointerLeave() noexcept {
    if (state_->hover) {
        state_->hover.reset();
        Invalidate();
    }
}

void TableView::OnScrollCancelled() noexcept {
    state_->motion_x.Cancel();
    state_->motion_y.Cancel();
}

bool TableView::OnPointer(const PointerEvent& e) {
    using Type = PointerEvent::Type;
    using Drag = State::Drag;
    auto& s    = *state_;
    if (e.type_ == Type::CANCEL) {
        const auto drag = std::exchange(s.drag, Drag::NONE);
        if (drag == Drag::RESIZE) {
            SetColumnWidth(s.pressed, s.start_width);
        }
        OnPointerLeave();
        OnScrollCancelled();
        s.last_click.reset();
        s.tick.reset();
        return drag != Drag::NONE;
    }
    if (!IsEnabled() || s.reading || s.submitting || !std::isfinite(e.x_) || !std::isfinite(e.y_)) {
        return false;
    }
    const auto now = Window::Clock::now();
    if (e.type_ == Type::SCROLL) {
        const bool paced      = HasDisplayClock() && !GetWindowAppearance().reduced_motion_;
        auto       horizontal = e;
        horizontal.scroll_y_  = s.rtl ? -e.scroll_x_ : e.scroll_x_;
        auto x = s.motion_x.Handle(horizontal, s.x, s.limit_x, paced, now, s.Track(true).height());
        auto y = s.motion_y.Handle(e, s.y, s.limit_y, paced, now, s.body);
        if (!x && !y) {
            return false;
        }
        Offset(x.value_or(s.x), y.value_or(s.y));
        if (s.motion_x.IsActive() || s.motion_y.IsActive()) {
            Invalidate();
        }
        return true;
    }
    const auto u    = s.Axis(e.x_);
    s.pointer       = SkPoint::Make(e.x_, e.y_);
    const auto cell = CellAt(s.pointer);
    if (e.type_ == Type::DOWN && e.button_ == PointerEvent::Button::PRIMARY) {
        OnScrollCancelled();
        s.drag = Drag::NONE;
        s.tick.reset();
        if (s.editing && !s.error.empty()) {
            BeginEdit();
            return true;
        }
        if (s.editing && !CommitEdit()) {
            return true;
        }
        RequestFocus();
        for (bool hor : {false, true}) {
            if (!(hor ? s.horizontal : s.vertical)) {
                continue;
            }
            const auto pos = hor ? u : e.y_;
            if (!s.Track(hor).contains(hor ? e.y_ : u, pos)) {
                continue;
            }
            const auto t = s.Thumb(hor);
            s.grab       = pos >= t.top() && pos < t.bottom() ? (pos - t.top()) / t.height() : .5f;
            s.drag       = hor ? Drag::X : Drag::Y;
            s.last_click.reset();
            break;
        }
        if (s.drag == Drag::NONE) {
            if (e.y_ < s.header_height) {
                s.last_click.reset();
                if (auto c = s.Divider(e.x_)) {
                    s.pressed     = *c;
                    s.start_width = s.columns[*c].width_;
                    s.origin      = u;
                    s.drag        = Drag::RESIZE;
                    return true;
                }
                if (auto c = s.ColumnAt(e.x_); c && s.sortable) {
                    s.pressed = *c;
                    s.drag    = Drag::HEADER;
                    return true;
                }
                return false;
            }
            if (!cell || !s.Valid(*cell)) {
                return false;
            }
            if (s.data->IsHierarchical() && !s.data->IsRowEnabled(cell->id_)) {
                return true;
            }
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
            if (s.tree && !cell->column_) {
                const auto area = s.tree->GetDisclosureBounds(cell->id_);
                if (area && area->contains(e.x_, e.y_)) {
                    s.last_click.reset();
                    s.tree->SetExpanded(cell->id_, !s.tree->IsExpanded(cell->id_));
                    return true;
                }
            }
#endif
            if (e.toggle_selection_) {
                s.anchor = s.current = cell->column_;
                s.last_click.reset();
                return s.data->Selection().Toggle(cell->id_);
            }
            const bool twice = s.last_click == cell && !e.extend_selection_ &&
                               now - s.click_time < std::chrono::milliseconds(400);
            if (!SelectCell(*cell, e.extend_selection_)) {
                return true;
            }
            s.click_time = now;
            if (twice) {
                s.last_click.reset();
                Activate(*cell);
            } else {
                if (!e.extend_selection_) {
                    s.last_click = cell;
                } else {
                    s.last_click.reset();
                }
                s.drag = Drag::RANGE;
            }
            return true;
        }
    }
    if (e.type_ == Type::UP) {
        const auto drag = std::exchange(s.drag, Drag::NONE);
        s.tick.reset();
        if (drag == Drag::HEADER && e.y_ >= 0 && e.y_ < s.header_height &&
            s.ColumnAt(e.x_) == s.pressed) {
            RequestSort(s.pressed);
        }
        if (drag == Drag::RESIZE && s.pressed < s.columns.size() &&
            s.columns[s.pressed].width_ != s.start_width) {
            EmitEvent("column-resized", static_cast<double>(s.pressed));
        }
        return drag != Drag::NONE;
    }
    if (e.type_ != Type::MOVE && e.type_ != Type::DOWN) {
        return false;
    }
    if (s.drag == Drag::RESIZE) {
        SetColumnWidth(
            s.pressed,
            std::clamp(s.start_width + (u - s.origin), State::min_width, State::max_width));
        return true;
    }
    if (s.drag == Drag::X || s.drag == Drag::Y) {
        const bool hor = s.drag == Drag::X;
        if (auto f =
                Detail::GetScrollFraction(s.Track(hor), s.Thumb(hor), hor ? u : e.y_, s.grab)) {
            Offset(hor ? *f * s.limit_x : s.x, hor ? s.y : *f * s.limit_y);
        }
        return true;
    }
    if (s.drag == Drag::RANGE) {
        if (cell && *cell != GetCurrentCell()) {
            s.last_click.reset();
            SelectCell(*cell, true);
        }
        if (!cell) {
            if (!s.tick) {
                s.tick = now;
            }
            Invalidate();
        } else {
            s.tick.reset();
        }
        return true;
    }
    const auto hover = cell ? std::optional(cell->id_) : std::nullopt;
    if (std::exchange(s.hover, hover) != hover) {
        Invalidate();
    }
    return s.drag != Drag::NONE;
}

bool TableView::OnFrame(Window::Clock::time_point time) {
    auto& s = *state_;
    if (s.motion_x.IsActive() || s.motion_y.IsActive()) {
        const auto x = s.motion_x.Advance(time, s.limit_x);
        const auto y = s.motion_y.Advance(time, s.limit_y);
        Offset(x.value_or(s.x), y.value_or(s.y));
    }
    if (s.tick && s.drag == State::Drag::RANGE && s.body > 0 && s.width > State::gutter) {
        const double dt =
            std::clamp(std::chrono::duration<double>(time - *s.tick).count(), 0., .05);
        s.tick            = time;
        const auto scroll = [&](float p, float start, float end) {
            return std::clamp(p - std::clamp(p, start, end), -80.f, 80.f) * 12 * dt;
        };
        const auto   px = s.Axis(s.pointer.x()), py = s.pointer.y();
        const float  right  = s.width - (s.vertical ? State::gutter : 0.f);
        const float  bottom = s.header_height + s.body;
        const double dx = scroll(px, 0, right), dy = scroll(py, s.header_height, bottom);
        const double x = s.x, y = s.y;
        Offset(x + dx, y + dy);
        if (s.drag != State::Drag::RANGE) {
            return false;
        }
        const float hit = s.Axis(std::clamp(px, 0.f, std::nextafter(right, 0.f)));
        if (auto cell = CellAt({hit, std::clamp(py, s.header_height, std::nextafter(bottom, 0.f))});
            cell && *cell != GetCurrentCell()) {
            SelectCell(*cell, true);
        }
        if (dt == 0 || s.x != x || s.y != y) {
            return true;
        }
        s.tick.reset();
    }
    return s.motion_x.IsActive() || s.motion_y.IsActive();
}

void TableView::OnFocusChanged(bool focused) {
    auto& s = *state_;
    ++s.paste;
    if (std::exchange(s.focus, focused) != focused) {
        Invalidate();
    }
}

void TableView::Activate(Cell cell) {
    auto& s    = *state_;
    auto  data = s.data;
    if (EmitEvent("cell-activated", static_cast<double>(cell.column_)) && s.editable &&
        s.data == data && cell == GetCurrentCell()) {
        BeginEdit();
    }
}

bool TableView::MoveTo(std::size_t row, std::size_t column, bool extend) {
    auto& s = *state_;
    if (!s.data) {
        return false;
    }
    if (s.data->IsHierarchical()) {
        const auto cell    = GetCurrentCell();
        const bool forward = !cell || row >= s.data->IndexOf(cell->id_).value_or(0);
        auto       enabled = s.data->EnabledRow(row, forward);
        if (!enabled) {
            enabled = s.data->EnabledRow(row, !forward);
        }
        if (!enabled) {
            return false;
        }
        row = *enabled;
    }
    auto id = s.data->IdAt(row);
    if (!id) {
        return false;
    }
    Cell cell{*id, column};
    return SelectCell(cell, extend) && RevealCell(cell);
}

bool TableView::OnKeyInput(const KeyEvent& e) {
    if (!e.pressed_ || e.alt_ || e.control_ || e.super_ || !IsEnabled()) {
        return false;
    }
    if (e.symbol_ == 0xffbf) {
        return BeginEdit();  // F2
    }
    if (e.symbol_ != 0xff55 && e.symbol_ != 0xff56) {
        return false;
    }
    auto& s    = *state_;
    auto  cell = GetCurrentCell();
    if (!cell) {
        return MoveTo(0, 0, false);
    }
    const auto row  = *s.data->IndexOf(cell->id_);
    const auto page = std::max<std::size_t>(1, s.body / s.row_height);
    return MoveTo(
        e.symbol_ == 0xff55 ? row - std::min(row, page) : std::min(s.Count() - 1, row + page),
        s.current,
        e.shift_);
}

bool TableView::OnTextInput(const TextInputEvent& e) {
    auto& s = *state_;
    if (!IsEnabled() || s.reading || !s.Count() || s.columns.empty() ||
        e.type_ != TextInputEvent::Type::COMMAND) {
        return false;
    }
    const auto cell = GetCurrentCell();
    const auto row  = cell ? *s.data->IndexOf(cell->id_) : 0;
    const auto col  = s.current;
    switch (e.command_) {
    case TextCommand::PASTE: return RequestPaste();
    case TextCommand::ENTER:
    case TextCommand::ACTIVATE:
        if (!cell) {
            return MoveTo(0, 0, false);
        }
        Activate(*cell);
        return true;
    case TextCommand::ESCAPE:
        if (s.editing) {
            CancelEdit();
            return true;
        }
        return cell && SelectCell(*cell);
    case TextCommand::SELECT_ALL: {
        if (s.selecting || s.submitting) {
            return false;
        }
        if (s.editing && !CommitEdit()) {
            return true;
        }
        if (!s.Count() || s.columns.empty()) {
            return false;
        }
        const auto old    = s.current;
        s.anchor          = 0;
        s.current         = s.columns.size() - 1;
        s.selecting       = true;
        auto       data   = s.data;
        const bool result = data->Selection().SelectAll();
        s.selecting       = false;
        if (s.data != data) {
            return true;
        }
        ++s.paste;
        Invalidate();
        InvalidateAccessibilityTree();
        if (result && (!cell || cell != GetCurrentCell() || old != s.current)) {
            EmitEvent("current-cell-changed", static_cast<double>(s.current));
        }
        return result;
    }
    case TextCommand::UP: return MoveTo(row ? row - 1 : 0, col, e.extend_);
    case TextCommand::DOWN:
        return MoveTo(cell ? std::min(row + 1, s.Count() - 1) : 0, col, e.extend_);
    case TextCommand::HOME: return MoveTo(row, 0, e.extend_);
    case TextCommand::END:  return MoveTo(row, s.columns.size() - 1, e.extend_);
    case TextCommand::LEFT:
    case TextCommand::RIGHT:
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
        if (s.tree && cell && !col && !e.extend_ &&
            s.tree->HandleTreeKey(*cell, (e.command_ == TextCommand::RIGHT) != s.rtl)) {
            return true;
        }
#endif
        return MoveTo(
            row,
            !cell                                        ? 0
            : (e.command_ == TextCommand::LEFT) != s.rtl ? (col ? col - 1 : 0)
                                                         : std::min(col + 1, s.columns.size() - 1),
            e.extend_);
    default: return false;
    }
}
}
