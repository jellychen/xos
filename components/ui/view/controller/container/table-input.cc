/**
 * @file table-input.cc
 * @brief Map pointer and keyboard input to table selection, column resizing and scrolling.
 */

#include "table-impl.h"
#include "../../../backend/key-event.h"

namespace XOS::UI {
/**
 * @brief Hit-test a resizable column separator in the header.
 * @param px Horizontal position in local coordinates.
 * @return The matching position, or no value if unavailable.
 */
std::optional<std::size_t> TableView::State::Divider(float px) const noexcept {
    if (!resizable_) {
        return {};
    }
    const float u = Axis(px);

    /*
     * Look just to the leading side of a separator, including the pinned boundary.
     */
    for (float delta : {0.f, -4.f}) {
        auto c = ColumnAt(Axis(u + delta));
        if (!c) {
            continue;
        }
        const auto end = Edge(*c) + columns_[*c].width_;
        if (std::abs(end - u) <= 4 && end <= width_ - (vertical_ ? gutter_ : 0.f)) {
            return c;
        }
    }
    return {};
}

/**
 * @brief Choose a cursor for the interaction under the pointer.
 * @param p P.
 * @param captured Captured.
 * @return Cursor to display at the supplied position.
 */
CursorKind TableView::GetDefaultCursorKindAt(SkPoint p, bool captured) const noexcept {
    auto& s = *state_;
    if ((captured && s.drag_ == State::Drag::RESIZE) ||
        (p.y() < s.header_height_ && s.Divider(p.x()))) {
        return CursorKind::COL_RESIZE;
    }
    if (p.y() < s.header_height_ && s.sortable_ && s.ColumnAt(p.x())) {
        return CursorKind::POINTER;
    }
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (s.tree_ && !captured) {
        if (auto cell = CellAt(p); cell && !cell->column_ && s.data_->IsRowEnabled(cell->id_)) {
            if (auto area = s.tree_->GetDisclosureBounds(cell->id_);
                area && area->contains(p.x(), p.y())) {
                return CursorKind::POINTER;
            }
        }
    }
#endif
    return CursorKind::AUTO;
}

/**
 * @brief Clear transient hover feedback when the pointer leaves.
 */
void TableView::OnPointerLeave() noexcept {
    if (state_->hover_) {
        state_->hover_.reset();
        Invalidate();
    }
}

/**
 * @brief End the active scroll gesture without applying further momentum.
 */
void TableView::OnScrollCancelled() noexcept {
    state_->motion_x_.Cancel();
    state_->motion_y_.Cancel();
}

/**
 * @brief Handle a pointer sample in local view coordinates.
 * @param e E.
 * @return True if the control handled the pointer event.
 */
bool TableView::OnPointer(const PointerEvent& e) {
    using Type = PointerEvent::Type;
    using Drag = State::Drag;
    auto& s    = *state_;
    if (e.type_ == Type::CANCEL) {
        const auto drag = std::exchange(s.drag_, Drag::NONE);
        if (drag == Drag::RESIZE) {
            SetColumnWidth(s.pressed_, s.start_width_);
        }
        OnPointerLeave();
        OnScrollCancelled();
        s.last_click_.reset();
        s.tick_.reset();
        return drag != Drag::NONE;
    }
    if (!IsEnabled() || s.reading_ || s.submitting_ || !std::isfinite(e.x_) ||
        !std::isfinite(e.y_)) {
        return false;
    }
    const auto now = Window::Clock::now();
    if (e.type_ == Type::SCROLL) {
        const bool paced      = HasDisplayClock() && !GetWindowAppearance().reduced_motion_;
        auto       horizontal = e;
        horizontal.scroll_y_  = s.rtl_ ? -e.scroll_x_ : e.scroll_x_;
        auto x =
            s.motion_x_.Handle(horizontal, s.x_, s.limit_x_, paced, now, s.Track(true).height());
        auto y = s.motion_y_.Handle(e, s.y_, s.limit_y_, paced, now, s.body_);
        if (!x && !y) {
            return false;
        }
        Offset(x.value_or(s.x_), y.value_or(s.y_));
        if (s.motion_x_.IsActive() || s.motion_y_.IsActive()) {
            Invalidate();
        }
        return true;
    }
    const auto u    = s.Axis(e.x_);
    s.pointer_      = SkPoint::Make(e.x_, e.y_);
    const auto cell = CellAt(s.pointer_);
    if (e.type_ == Type::DOWN && e.button_ == PointerEvent::Button::PRIMARY) {
        OnScrollCancelled();
        s.drag_ = Drag::NONE;
        s.tick_.reset();
        if (s.editing_ && !s.error_.empty()) {
            BeginEdit();
            return true;
        }
        if (s.editing_ && !CommitEdit()) {
            return true;
        }
        RequestFocus();
        for (bool hor : {false, true}) {
            if (!(hor ? s.horizontal_ : s.vertical_)) {
                continue;
            }
            const auto pos = hor ? u : e.y_;
            if (!s.Track(hor).contains(hor ? e.y_ : u, pos)) {
                continue;
            }
            const auto t = s.Thumb(hor);
            s.grab_      = pos >= t.top() && pos < t.bottom() ? (pos - t.top()) / t.height() : .5f;
            s.drag_      = hor ? Drag::X : Drag::Y;
            s.last_click_.reset();
            break;
        }
        if (s.drag_ == Drag::NONE) {
            if (e.y_ < s.header_height_) {
                s.last_click_.reset();
                if (auto c = s.Divider(e.x_)) {
                    s.pressed_     = *c;
                    s.start_width_ = s.columns_[*c].width_;
                    s.origin_      = u;
                    s.drag_        = Drag::RESIZE;
                    return true;
                }
                if (auto c = s.ColumnAt(e.x_); c && s.sortable_) {
                    s.pressed_ = *c;
                    s.drag_    = Drag::HEADER;
                    return true;
                }
                return false;
            }
            if (!cell || !s.Valid(*cell)) {
                return false;
            }
            if (s.data_->IsHierarchical() && !s.data_->IsRowEnabled(cell->id_)) {
                return true;
            }
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
            if (s.tree_ && !cell->column_) {
                const auto area = s.tree_->GetDisclosureBounds(cell->id_);
                if (area && area->contains(e.x_, e.y_)) {
                    s.last_click_.reset();
                    s.tree_->SetExpanded(cell->id_, !s.tree_->IsExpanded(cell->id_));
                    return true;
                }
            }
#endif
            if (e.toggle_selection_) {
                s.anchor_ = s.current_ = cell->column_;
                s.last_click_.reset();
                return s.data_->Selection().Toggle(cell->id_);
            }
            const bool twice = s.last_click_ == cell && !e.extend_selection_ &&
                               now - s.click_time_ < std::chrono::milliseconds(400);
            if (!SelectCell(*cell, e.extend_selection_)) {
                return true;
            }
            s.click_time_ = now;
            if (twice) {
                s.last_click_.reset();
                Activate(*cell);
            } else {
                if (!e.extend_selection_) {
                    s.last_click_ = cell;
                } else {
                    s.last_click_.reset();
                }
                s.drag_ = Drag::RANGE;
            }
            return true;
        }
    }
    if (e.type_ == Type::UP) {
        const auto drag = std::exchange(s.drag_, Drag::NONE);
        s.tick_.reset();
        if (drag == Drag::HEADER && e.y_ >= 0 && e.y_ < s.header_height_ &&
            s.ColumnAt(e.x_) == s.pressed_) {
            RequestSort(s.pressed_);
        }
        if (drag == Drag::RESIZE && s.pressed_ < s.columns_.size() &&
            s.columns_[s.pressed_].width_ != s.start_width_) {
            EmitEvent("column-resized", static_cast<double>(s.pressed_));
        }
        return drag != Drag::NONE;
    }
    if (e.type_ != Type::MOVE && e.type_ != Type::DOWN) {
        return false;
    }
    if (s.drag_ == Drag::RESIZE) {
        SetColumnWidth(
            s.pressed_,
            std::clamp(s.start_width_ + (u - s.origin_), State::min_width_, State::max_width_));
        return true;
    }
    if (s.drag_ == Drag::X || s.drag_ == Drag::Y) {
        const bool hor = s.drag_ == Drag::X;
        if (auto f =
                Detail::GetScrollFraction(s.Track(hor), s.Thumb(hor), hor ? u : e.y_, s.grab_)) {
            Offset(hor ? *f * s.limit_x_ : s.x_, hor ? s.y_ : *f * s.limit_y_);
        }
        return true;
    }
    if (s.drag_ == Drag::RANGE) {
        if (cell && *cell != GetCurrentCell()) {
            s.last_click_.reset();
            SelectCell(*cell, true);
        }
        if (!cell) {
            if (!s.tick_) {
                s.tick_ = now;
            }
            Invalidate();
        } else {
            s.tick_.reset();
        }
        return true;
    }
    const auto hover = cell ? std::optional(cell->id_) : std::nullopt;
    if (std::exchange(s.hover_, hover) != hover) {
        Invalidate();
    }
    return s.drag_ != Drag::NONE;
}

/**
 * @brief Advance pending work at the host frame timestamp.
 * @param time Frame timestamp supplied by the host.
 * @return True when another animation frame is needed.
 */
bool TableView::OnFrame(Window::Clock::time_point time) {
    auto& s = *state_;
    if (s.motion_x_.IsActive() || s.motion_y_.IsActive()) {
        const auto x = s.motion_x_.Advance(time, s.limit_x_);
        const auto y = s.motion_y_.Advance(time, s.limit_y_);
        Offset(x.value_or(s.x_), y.value_or(s.y_));
    }
    if (s.tick_ && s.drag_ == State::Drag::RANGE && s.body_ > 0 && s.width_ > State::gutter_) {
        const double dt =
            std::clamp(std::chrono::duration<double>(time - *s.tick_).count(), 0., .05);
        s.tick_           = time;
        const auto scroll = [&](float p, float start, float end) {
            return std::clamp(p - std::clamp(p, start, end), -80.f, 80.f) * 12 * dt;
        };
        const auto   px = s.Axis(s.pointer_.x()), py = s.pointer_.y();
        const float  right  = s.width_ - (s.vertical_ ? State::gutter_ : 0.f);
        const float  bottom = s.header_height_ + s.body_;
        const double dx = scroll(px, 0, right), dy = scroll(py, s.header_height_, bottom);
        const double x = s.x_, y = s.y_;
        Offset(x + dx, y + dy);
        if (s.drag_ != State::Drag::RANGE) {
            return false;
        }
        const float hit = s.Axis(std::clamp(px, 0.f, std::nextafter(right, 0.f)));
        if (auto cell =
                CellAt({hit, std::clamp(py, s.header_height_, std::nextafter(bottom, 0.f))});
            cell && *cell != GetCurrentCell()) {
            SelectCell(*cell, true);
        }
        if (dt == 0 || s.x_ != x || s.y_ != y) {
            return true;
        }
        s.tick_.reset();
    }
    return s.motion_x_.IsActive() || s.motion_y_.IsActive();
}

/**
 * @brief Update keyboard interaction and appearance after a focus change.
 * @param focused Whether the element has keyboard focus.
 */
void TableView::OnFocusChanged(bool focused) {
    auto& s = *state_;
    ++s.paste_;
    if (std::exchange(s.focus_, focused) != focused) {
        Invalidate();
    }
}

/**
 * @brief Invoke the default action for a table cell.
 * @param cell Row identity and column position.
 */
void TableView::Activate(Cell cell) {
    auto& s    = *state_;
    auto  data = s.data_;
    if (EmitEvent("cell-activated", static_cast<double>(cell.column_)) && s.editable_ &&
        s.data_ == data && cell == GetCurrentCell()) {
        BeginEdit();
    }
}

/**
 * @brief Navigate to the requested row and column.
 * @param row Zero-based row position.
 * @param column Zero-based column position.
 * @param extend Whether to retain the current selection anchor.
 * @return True if the operation succeeds.
 */
bool TableView::MoveTo(std::size_t row, std::size_t column, bool extend) {
    auto& s = *state_;
    if (!s.data_) {
        return false;
    }
    if (s.data_->IsHierarchical()) {
        const auto cell    = GetCurrentCell();
        const bool forward = !cell || row >= s.data_->IndexOf(cell->id_).value_or(0);
        auto       enabled = s.data_->EnabledRow(row, forward);
        if (!enabled) {
            enabled = s.data_->EnabledRow(row, !forward);
        }
        if (!enabled) {
            return false;
        }
        row = *enabled;
    }
    auto id = s.data_->IdAt(row);
    if (!id) {
        return false;
    }
    Cell cell{*id, column};
    return SelectCell(cell, extend) && RevealCell(cell);
}

/**
 * @brief Handle a physical key event before text input processing.
 * @param e E.
 * @return True if the key was handled.
 */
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
    const auto row  = *s.data_->IndexOf(cell->id_);
    const auto page = std::max<std::size_t>(1, s.body_ / s.row_height_);
    return MoveTo(
        e.symbol_ == 0xff55 ? row - std::min(row, page) : std::min(s.Count() - 1, row + page),
        s.current_,
        e.shift_);
}

/**
 * @brief Route text editing commands from the native input system.
 * @param e E.
 * @return True if the input was consumed.
 */
bool TableView::OnTextInput(const TextInputEvent& e) {
    auto& s = *state_;
    if (!IsEnabled() || s.reading_ || !s.Count() || s.columns_.empty() ||
        e.type_ != TextInputEvent::Type::COMMAND) {
        return false;
    }
    const auto cell = GetCurrentCell();
    const auto row  = cell ? *s.data_->IndexOf(cell->id_) : 0;
    const auto col  = s.current_;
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
        if (s.editing_) {
            CancelEdit();
            return true;
        }
        return cell && SelectCell(*cell);
    case TextCommand::SELECT_ALL: {
        if (s.selecting_ || s.submitting_) {
            return false;
        }
        if (s.editing_ && !CommitEdit()) {
            return true;
        }
        if (!s.Count() || s.columns_.empty()) {
            return false;
        }
        const auto old    = s.current_;
        s.anchor_         = 0;
        s.current_        = s.columns_.size() - 1;
        s.selecting_      = true;
        auto       data   = s.data_;
        const bool result = data->Selection().SelectAll();
        s.selecting_      = false;
        if (s.data_ != data) {
            return true;
        }
        ++s.paste_;
        Invalidate();
        InvalidateAccessibilityTree();
        if (result && (!cell || cell != GetCurrentCell() || old != s.current_)) {
            EmitEvent("current-cell-changed", static_cast<double>(s.current_));
        }
        return result;
    }
    case TextCommand::UP: return MoveTo(row ? row - 1 : 0, col, e.extend_);
    case TextCommand::DOWN:
        return MoveTo(cell ? std::min(row + 1, s.Count() - 1) : 0, col, e.extend_);
    case TextCommand::HOME: return MoveTo(row, 0, e.extend_);
    case TextCommand::END:  return MoveTo(row, s.columns_.size() - 1, e.extend_);
    case TextCommand::LEFT:
    case TextCommand::RIGHT:
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
        if (s.tree_ && cell && !col && !e.extend_ &&
            s.tree_->HandleTreeKey(*cell, (e.command_ == TextCommand::RIGHT) != s.rtl_)) {
            return true;
        }
#endif
        return MoveTo(
            row,
            !cell ? 0
            : (e.command_ == TextCommand::LEFT) != s.rtl_
                ? (col ? col - 1 : 0)
                : std::min(col + 1, s.columns_.size() - 1),
            e.extend_);
    default: return false;
    }
}
}
