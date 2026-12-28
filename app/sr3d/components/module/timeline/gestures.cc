/** @file gestures.cc
 *  @brief Group retiming, magnetic alignment and continuous navigation in screen units.
 */
#include "v.h"
#include <algorithm>
#include <cmath>

namespace XOS::Sr3d::Detail {
bool Timeline::SelectionBounds(int& low, int& high) const {
    low  = extent_;
    high = 0;
    for (auto [i, f] : chosen_) {
        low  = std::min(low, f);
        high = std::max(high, f);
    }
    return low < high;
}

namespace {
int ProjectFrame(int f, int delta, int stretch, int anchor) {
    if (stretch < 0 || anchor == stretch) {
        return f + delta;
    }
    return f + int(std::round(double(f - anchor) * delta / (stretch - anchor)));
}
}

int Timeline::Moved(int f) const {
    return ProjectFrame(f, delta_, stretch_, anchor_);
}

bool Timeline::CanMoveKeys(int shift) const {
    if (!shift) {
        return true;
    }
    int track = -1, last = -1;
    for (const auto& [i, f] : chosen_) {
        const int dst = stretch_ >= 0 ? Moved(f) : f + shift;
        if (!MovableKey(i) || unsigned(dst) > unsigned(extent_) || (i == track && dst <= last) ||
            ((Channel() >= 0 ? Curve(focus_axis_).contains(dst) : Keys(i).contains(dst)) &&
             !chosen_.contains({i, dst}))) {
            return false;
        }
        track = i;
        last  = dst;
    }
    return true;
}

void Timeline::DragKeys(float x, float y, bool free) {
    if (AxisLocked()) {
        return;
    }
    free_drag_                = free;
    const int   previous      = delta_;
    const float previousValue = dy_;
    const float dx            = constraint_ == Constraint::VALUE
                                    ? 0
                                    : (x - down_.x()) * span_ / TimeWidth() + left_ - initial_left_;
    const int   start         = stretch_ >= 0 ? stretch_ : frame_;
    delta_                    = chosen_.empty() ? 0 : int(std::round(dx));
    snapped_                  = -1;
    // Magnet strength stays constant in pixels, independently of zoom level.
    if (!free && !chosen_.empty() && std::abs(dx) * TimeWidth() / span_ > 3) {
        float      distance = 6.f;
        const auto offer    = [&](int frame) {
            const float gap = std::abs(frame - start - dx) * TimeWidth() / span_;
            if (frame != start && gap < distance) {
                distance = gap;
                snapped_ = frame;
            }
        };
        offer(start_);
        offer(end_);
        if (stretch_ >= 0) {
            offer(frame_);
        }
        const int radius = int(std::ceil(6 * span_ / TimeWidth()));
        const int at     = start + delta_;
        for (int f = std::max(0, at - radius); f <= std::min(extent_, at + radius); ++f) {
            if (marks_[f]) {
                offer(f);
            }
        }
        if (snapped_ >= 0) {
            delta_ = snapped_ - start;
        }
    }
    if (stretch_ >= 0) {
        const int least = start > anchor_ ? anchor_ + 1 : 0;
        const int most  = start > anchor_ ? extent_ : anchor_ - 1;
        delta_          = std::clamp(start + delta_, least, most) - start;
    } else {
        for (auto [i, f] : chosen_) {
            delta_ = std::clamp(delta_, -f, extent_ - f);
        }
    }
    if (snapped_ != start + delta_) {
        snapped_ = -1;
    }
    if (delta_ != previous) {
        blocked_ = !CanMoveKeys(delta_);
    }
    if (axis_ >= 0) {
        const float height = down_.y() - y;
        // A small vertical tremor while retiming must not change the authored value.
        dy_ = constraint_ == Constraint::TIME ||
                      (constraint_ == Constraint::FREE && std::abs(height) < 2.5f)
                  ? 0
                  : height * (high_ - low_) / std::max(1.f, LaneBottom() - kRows - 20);
    }
    if (Channel() < 0 || chosen_.empty() || (dy_ == previousValue && delta_ == previous)) {
        return;
    }
    if (blocked_ || (!delta_ && !dy_)) {
        draft_.reset();
        return;
    }
    // Keep a sorted preview for the painter. Crossing another key changes both
    // neighbors and auto tangents. Update only the knots affected by the gesture.
    const auto& source = graph_->channels_[Channel()];
    const int   prior  = draft_ ? previous : 0;
    if (!draft_) {
        draft_ = source;
    }
    for (auto [i, f] : chosen_) {
        draft_->erase(ProjectFrame(f, prior, stretch_, anchor_));
    }
    for (auto [i, f] : chosen_) {
        auto it = source.find(f);
        if (it == source.end()) {
            continue;
        }
        auto key = it->second;
        key.value_ += dy_;
        if (property_ == 2) {
            key.value_ = std::max(.001f, key.value_);
        }
        draft_->emplace(Moved(f), key);
    }
}

bool Timeline::EdgeScroll(Clock::time_point now) {
    if (pressed_ == Target::NONE && pan_speed_ != 0) {
        const float dt =
            std::clamp(std::chrono::duration<float>(now - pan_time_).count(), 0.f, .05f);
        pan_time_           = now;
        const float falloff = std::exp(-dt * 10);
        const float before  = left_;
        left_ = std::clamp(left_ + pan_speed_ * (1 - falloff) * .1f, 0.f, extent_ - span_);
        pan_speed_ *= falloff;
        if (before == left_ || std::abs(pan_speed_) * TimeWidth() / span_ < 8 || !animate_) {
            pan_speed_ = 0;
        }
        return false;
    }
    if ((pressed_ == Target::KEY && constraint_ == Constraint::VALUE) ||
        (!IsKeyDrag(pressed_) && pressed_ != Target::RULER) || span_ >= extent_) {
        return false;
    }
    const auto  x    = cursor_.x();
    const float edge = x < Left() ? x - Left() : std::max(0.f, x - Left() - TimeWidth());
    const float dt = std::clamp(std::chrono::duration<float>(now - drag_time_).count(), 0.f, .05f);
    drag_time_     = now;
    if (!edge || std::abs(x - down_.x()) < 3) {
        return false;
    }
    const float before = left_;
    left_ =
        std::clamp(left_ + std::clamp(edge / 60.f, -1.f, 1.f) * span_ * dt, 0.f, extent_ - span_);
    if (left_ == before) {
        return false;
    }
    if (pressed_ == Target::RULER) {
        const int target = ScrubFrame(std::clamp(x, Left(), Left() + TimeWidth()), free_drag_);
        if (target != frame_) {
            Seek(target);
        }
    } else {
        DragKeys(x, cursor_.y(), free_drag_);
    }
    return true;
}
}
