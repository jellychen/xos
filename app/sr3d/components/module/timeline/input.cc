/** @file input.cc
 *  @brief One captured gesture per edit, with ruler and key positions in the same coordinate space.
 */
#include "v.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::Sr3d::Detail {
float Timeline::Y(int i) const {
    return kRows + (i + .5f) * kRow - scroll_;
}

int Timeline::Row(float y) const {
    const int i = int(std::floor((y - kRows + scroll_) / kRow));
    return i >= 0 && unsigned(i) < rows_.size() ? rows_[i] : -1;
}

Timeline::Target Timeline::Hit(float x, float y) const {
    const float w = GetBounds().width();
    if (y < 3) {
        return Target::RESIZE;
    }
    if (y < kBar) {
        if (x < 31) {
            return Target::VIEW;
        }
        if (x < 77) {
            return Target::FRAME;
        }
        if (x < 104) {
            return Target::INSERT;
        }
        if (!Summary() && !folded_ && x >= 108 && x < 165) {
            return Target::MODE;
        }
        if (ShowPhysics(w) && x >= PhysicsLeft() && x < PhysicsLeft() + PhysicsWidth(w)) {
            return Target::PHYSICS;
        }
        if (ShowAuto(w) && x >= AutoLeft(w) && x < AutoLeft(w) + 24) {
            return Target::AUTO_KEY;
        }
        const int index = int(std::floor((x - w / 2 + 57) / 19));
        if (index >= 0 && index < 6) {
            return Target(int(Target::FIRST) + index);
        }
        if (x >= w - 26) {
            return Target::FOLD;
        }
        if (x >= w - 89) {
            return Target::END;
        }
        if (x >= w - 152) {
            return Target::START;
        }
        return Target::NONE;
    }
    if (folded_) {
        return Target::NONE;
    }
    if (!Summary() && x < Left() - 10) {
        if (y < kRows) {
            return x < 56 ? Target::FPS : x < 104 ? Target::LOOP : Target::ERASE;
        }
        if (view_ == View::CURVES) {
            if (y >= LaneBottom()) {
                return Target::NONE;
            }
            if (LaneBottom() >= kRows + 66 && y >= kRows + 47 && y < kRows + 67 && x >= 12 &&
                x < 118) {
                if (Channel() < 0 || x < 76) {
                    return Target::EASING;
                }
                return x < 97 ? Target::LOCK : Target::MUTE;
            }
            if (Channel() >= 0 && LaneBottom() >= kRows + 87 && y >= kRows + 67 && y < kRows + 88 &&
                x >= 12 && x < 118) {
                if (x >= 76) {
                    return x < 97 ? Target::BEZIER : Target::LINK;
                }
                if (PointFrame() >= 0) {
                    return Target::VALUE;
                }
            }
            if (y < kRows + 25) {
                return Target::PROPERTY;
            }
            if (y < kRows + 47 && x >= 13 && x < 115) {
                return Target(int(Target::AXIS_X) + int((x - 13) / 34));
            }
        }
        return Target::NONE;
    }
    if (y >= LaneBottom()) {
        const float left = OverviewX(left_), right = OverviewX(left_ + span_);
        if (x >= left - 8 && x <= left + 11) {
            return Target::NAV_LEFT;
        }
        if (x >= right - 11 && x <= right + 8) {
            return Target::NAV_RIGHT;
        }
        return Target::NAV_PAN;
    }
    if (y < kRows) {
        int first, last;
        if (y >= kRows - 8 && SelectionBounds(first, last) && X(last) - X(first) >= 16) {
            if (std::abs(x - X(first)) < 7) {
                return Target::SCALE_LEFT;
            }
            if (std::abs(x - X(last)) < 7) {
                return Target::SCALE_RIGHT;
            }
        }
        return Target::RULER;
    }
    if (Summary()) {
        return std::abs(y - SummaryY()) <= 9 && NearestKey(x, y, 7, true) >= 0 ? Target::KEY
                                                                               : Target::RULER;
    }
    if (view_ == View::CURVES) {
        for (bool incoming : {true, false}) {
            const auto grip = HandlePos(incoming);
            if (grip && SkPoint::Distance({x, y}, *grip) <= 6) {
                return incoming ? Target::TANGENT_LEFT : Target::TANGENT_RIGHT;
            }
        }
        return CurveAxis(x, y) >= 0 ? Target::KEY : Target::RULER;
    }
    return NearestKey(x, y, 7, false) >= 0 &&
                   std::abs(std::remainder(y - kRows + scroll_ - kRow / 2, kRow)) < 8
               ? Target::KEY
               : Target::BOX;
}

void Timeline::CancelGesture() {
    const auto target = std::exchange(pressed_, Target::NONE);
    draft_.reset();
    if (target == Target::START) {
        start_ = initial_;
    }
    if (target == Target::END) {
        end_ = initial_;
    }
    if (target == Target::FRAME || target == Target::RULER || IsKeyDrag(target)) {
        Seek(initial_);
    }
    if (target == Target::PAN || Navigator(target) || target == Target::RULER ||
        IsKeyDrag(target)) {
        SetWindow(initial_left_, initial_span_, false);
    }
    if (target == Target::RESIZE) {
        view_     = initial_view_;
        folded_   = initial_folded_;
        expanded_ = initial_expanded_;
        SetHeight(float(initial_), false);
    }
    blocked_   = false;
    delta_     = 0;
    dy_        = 0;
    nav_click_ = {};
    anchor_ = stretch_ = snapped_ = -1;
    pan_speed_                    = 0;
    Invalidate();
}

void Timeline::OnPointerLeave() noexcept {
    over_rig_=false;
    Feedback(Target::NONE);
    Invalidate();
}

bool Timeline::OnPointer(const UI::PointerEvent& e) {
    using Type   = UI::PointerEvent::Type;
    using Button = UI::PointerEvent::Button;
    if (sheet_) {
        if (e.type_ == Type::DOWN) {
            RequestFocus();
        }
        over_rig_=e.type_!=Type::CANCEL;
        sheet_->Pointer(e);
        Invalidate();
        return true;
    }
    if (!ready_) {
        return false;
    }
    const auto  previousCursor = cursor_;
    const float x = e.x_, y = e.y_;
    const auto  bounds = GetBounds();
    cursor_            = {x, y};
    Feedback(Hit(x, y), e.type_ == Type::DOWN);
    const float width = TimeWidth();
    if (e.type_ == Type::SCROLL) {
        pan_speed_ = 0;
        if (pressed_ != Target::NONE || folded_) {
            return true;
        }
        const float sx = e.ResolveScrollDistance(e.scroll_x_, width);
        const float sy = e.ResolveScrollDistance(e.scroll_y_, LaneBottom() - kRows);
        if (view_ == View::TRACKS && y >= kRows && y < LaneBottom() && !e.control_ &&
            !e.extend_selection_ && std::abs(sy) > std::abs(sx)) {
            const float max = std::max(0.f, kRows + rows_.size() * kRow - LaneBottom());
            scroll_         = std::clamp(scroll_ + sy, 0.f, max);
        } else if (e.extend_selection_ || std::abs(sx) > std::abs(sy)) {
            SetWindow(left_ + (sx ? sx : sy) * span_ / width, span_, false);
        } else if (sy != 0) {
            Zoom(
                x,
                std::clamp(sy * .006f, -.45f, .45f),
                e.scroll_source_ == UI::PointerEvent::ScrollSource::WHEEL);
        }
        Invalidate();
        return true;
    }
    if (e.type_ == Type::CONTEXT_MENU) {
        return true;
    }
    if (e.type_ == Type::DOWN) {
        RequestFocus();
        pan_speed_ = 0;
        editing_   = Target::NONE;
        digits_.clear();
        anchor_ = stretch_ = snapped_ = -1;
        free_drag_                    = e.extend_selection_;
        drag_time_ = pan_time_ = Clock::now();
        if (e.button_ == Button::SECONDARY) {
            return true;
        }
        pressed_      = e.button_ == Button::MIDDLE ? Target::PAN : hover_;
        zooming_      = false;
        blocked_      = false;
        initial_span_ = span_;
        down_         = cursor_;
        initial_left_ = left_;
        axis_         = -1;
        constraint_   = Constraint::FREE;
        if (pressed_ != Target::KEY || e.extend_selection_ || e.toggle_selection_) {
            key_click_ = {};
        }
        if (Channel() >= 0 && pressed_ == Target::RULER && y >= kRows && e.extend_selection_) {
            pressed_ = Target::BOX;
        }
        delta_   = 0;
        dy_      = 0;
        initial_ = pressed_ == Target::START ? start_ : pressed_ == Target::END ? end_ : frame_;
        if (Navigator(pressed_)) {
            Stop();
            const auto now = Clock::now();
            if (now - nav_click_ < std::chrono::milliseconds(380) &&
                std::abs(x - nav_click_x_) < 4) {
                nav_click_ = {};
                pressed_   = Target::NONE;
                Fit(false);
                return true;
            }
            if (pressed_ == Target::NAV_PAN &&
                (x < OverviewX(left_) || x > OverviewX(left_ + span_))) {
                SetWindow((x - Left()) / width * extent_ - span_ * .5f, span_, false);
            }
            // Grab the recentered span without changing the pointer's double-click origin.
            nav_grab_left_ = left_;
        }
        nav_click_ = {};
        if (pressed_ == Target::RESIZE) {
            initial_view_     = view_;
            initial_folded_   = folded_;
            initial_expanded_ = expanded_;
            down_.fY += bounds.top();
            initial_       = int(height_);
            transitioning_ = false;
        }
        if (IsHandle(pressed_) || IsKeyDrag(pressed_) || pressed_ == Target::BOX ||
            pressed_ == Target::RULER || pressed_ == Target::FRAME || pressed_ == Target::START ||
            pressed_ == Target::END) {
            Stop();
        }
        if (IsKeyDrag(pressed_) || pressed_ == Target::RULER) {
            SetFrameUpdatesEnabled(true);
        }
        if (pressed_ == Target::SCALE_LEFT || pressed_ == Target::SCALE_RIGHT) {
            int first, last;
            SelectionBounds(first, last);
            anchor_  = pressed_ == Target::SCALE_LEFT ? last : first;
            stretch_ = pressed_ == Target::SCALE_LEFT ? first : last;
            Seek(stretch_);
        }
        if (pressed_ == Target::KEY) {
            const int f     = NearestKey(x, y, 7, Summary());
            const int index = view_ == View::CURVES ? active_ : Row(y);
            if (view_ == View::CURVES) {
                axis_ = CurveAxis(x, y);
                FocusAxis(axis_);
            }
            const bool add = e.extend_selection_ || e.toggle_selection_;
            const bool selected =
                Summary()
                    ? std::ranges::any_of(chosen_, [f](const auto& id) { return id.second == f; })
                    : chosen_.contains({index, f});
            if (!add && !selected) {
                chosen_.clear();
            }
            const auto select = [&](int i) {
                if (!Keys(i).contains(f) || !MovableKey(i)) {
                    return;
                }
                if (add && chosen_.contains({i, f})) {
                    chosen_.erase({i, f});
                } else {
                    chosen_.emplace(i, f);
                }
            };
            if (Summary()) {
                for (int i : rows_) {
                    select(i);
                }
            } else {
                select(index);
            }
            Seek(f);
        }
        if (pressed_ == Target::RULER || pressed_ == Target::BOX) {
            if (!e.extend_selection_) {
                chosen_.clear();
            }
            if (pressed_ == Target::RULER) {
                Seek(ScrubFrame(x, e.extend_selection_));
            }
        }
        Invalidate();
        return true;
    }
    if (e.type_ == Type::CANCEL) {
        CancelGesture();
        return true;
    }
    const auto  action = pressed_;
    const float dx     = x - down_.x();
    const int   shift  = int(std::round(dx / (e.extend_selection_ ? 8.f : 2.f)));
    if (action == Target::NONE) {
        SetCursorStyle(
            hover_ == Target::RESIZE ? "row-resize"
            : hover_ == Target::FRAME || hover_ == Target::START || hover_ == Target::END ||
                    hover_ == Target::NAV_LEFT || hover_ == Target::NAV_RIGHT ||
                    hover_ == Target::SCALE_LEFT || hover_ == Target::SCALE_RIGHT
                ? "col-resize"
            : hover_ == Target::KEY || IsHandle(hover_) || hover_ == Target::NAV_PAN ? "grab"
            : hover_ == Target::RULER                                                ? "crosshair"
                                                                                     : "default");
    } else if (IsHandle(action)) {
        DragHandle(action == Target::TANGENT_LEFT, x, y, e.extend_selection_);
    } else if (Navigator(action)) {
        NavigatorDrag(dx);
    } else if (action == Target::RESIZE) {
        const float h = std::clamp(initial_ + down_.y() - bounds.top() - y, kBar, limit_);
        folded_       = h < (kBar + kCompact) * .5f;
        if (h >= kCompact + kRow && Summary()) {
            view_ = View::TRACKS;
        }
        if (h < kCompact + kRow && !folded_) {
            view_ = View::SUMMARY;
        }
        if (!Summary() && !folded_) {
            expanded_ = h;
        }
        Resize(h);
    } else if (action == Target::PAN) {
        left_           = std::clamp(initial_left_ - dx * span_ / width, 0.f, extent_ - span_);
        const auto  now = Clock::now();
        const float dt  = std::chrono::duration<float>(now - pan_time_).count();
        if (!animate_ || dt > .09f) {
            pan_speed_ = 0;
        } else if (e.type_ == Type::MOVE && x != previousCursor.x()) {
            const float speed = (previousCursor.x() - x) * span_ / width / std::max(.008f, dt);
            pan_speed_ = std::clamp(std::lerp(pan_speed_, speed, .55f), -2 * span_, 2 * span_);
        }
        pan_time_ = now;
    } else if (action == Target::FRAME || action == Target::RULER) {
        free_drag_ = e.extend_selection_;
        const int f =
            action == Target::FRAME ? initial_ + shift : ScrubFrame(x, e.extend_selection_);
        if (f != frame_) {
            Seek(f);
        }
    } else if (action == Target::START) {
        start_ = std::clamp(initial_ + shift, 0, end_ - 1);
    } else if (action == Target::END) {
        end_ = std::clamp(initial_ + shift, start_ + 1, kLastFrame);
    } else if (IsKeyDrag(action)) {
        DragKeys(x, y, e.extend_selection_);
    }
    if (e.type_ == Type::MOVE && (IsKeyDrag(action) || action == Target::RULER) &&
        (x < Left() || x > Left() + width) && span_ < extent_) {
        if (previousCursor.x() >= Left() && previousCursor.x() <= Left() + width) {
            drag_time_ = Clock::now();
        }
        SetFrameUpdatesEnabled(true);
    }
    if (e.type_ == Type::UP) {
        pressed_ = Target::NONE;
        if (IsHandle(action)) {
            CommitHandle();
        } else if (Navigator(action)) {
            if (std::abs(dx) < 3) {
                nav_click_   = Clock::now();
                nav_click_x_ = x;
            }
        } else if (action == Target::START || action == Target::END || action == Target::FRAME) {
            if (std::abs(dx) < 2 && shift == 0 && hover_ == action) {
                editing_ = action;
            }
            if (action != Target::FRAME) {
                CommitRange();
            }
        } else if (action == Target::PAN) {
            if (pan_speed_ != 0) {
                SetFrameUpdatesEnabled(true);
            }
        } else if (IsKeyDrag(action) && (delta_ || dy_)) {
            draft_.reset();
            key_click_ = {};
            if (!blocked_) {
                Commit(false);
            }
            blocked_ = false;
        } else if (
            action == Target::KEY && view_ == View::CURVES && !e.extend_selection_ &&
            !e.toggle_selection_ && chosen_.contains({active_, frame_}) &&
            SkPoint::Distance(down_, cursor_) < 3) {
            chosen_ = {
                {active_, frame_}
            };
        } else if (
            action == Target::KEY && view_ != View::CURVES && !e.extend_selection_ &&
            !e.toggle_selection_ && chosen_.contains({active_, frame_}) &&
            SkPoint::Distance(down_, cursor_) < 3) {
            const auto  now = Clock::now();
            const KeyId hit{active_, frame_};
            if (hit == last_click_ && now - key_click_ < std::chrono::milliseconds(380)) {
                key_click_ = {};
                ChangeView(View::CURVES);
                RevealChannel(frame_);
            } else {
                last_click_ = hit;
                key_click_  = now;
            }
        } else if (action == Target::BOX) {
            if (SkPoint::Distance(down_, cursor_) < 3) {
                Seek(Frame(x));
            } else if (view_ == View::CURVES) {
                const auto  box   = SkRect::MakeLTRB(down_.x(), down_.y(), x, y).makeSorted();
                const auto& line  = Curve(focus_axis_);
                const int   right = Frame(box.right());
                for (auto it = line.lower_bound(Frame(box.left()));
                     it != line.end() && it->first <= right;
                     ++it) {
                    if (box.contains(X(it->first), CurveY(it->second.value_))) {
                        chosen_.emplace(active_, it->first);
                    }
                }
            } else {
                const auto box = SkRect::MakeLTRB(down_.x(), down_.y(), x, y).makeSorted();
                for (int r = int(scroll_ / kRow); r < int(rows_.size()) && Y(r) <= box.bottom();
                     ++r) {
                    const int i = rows_[r];
                    if (Y(r) < box.top() || std::as_const(objects_)[i].locked_) {
                        continue;
                    }
                    for (const auto& [f, p] : Keys(i)) {
                        if (box.contains(X(f), Y(r))) {
                            chosen_.emplace(i, f);
                        }
                    }
                }
            }
        } else if (action == Target::RESIZE) {
            if (initial_view_ != view_) {
                FocusAxis(-1);
                solo_ = -1;
                RefreshGraph();
            }
            SetHeight(folded_ ? kBar : OpenHeight(), true);
        } else if (action == hover_ && ContainsLocalPoint(cursor_)) {
            Click(action);
        }
        snapped_ = anchor_ = stretch_ = -1;
    }
    Invalidate();
    return true;
}
}
