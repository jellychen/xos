/** @file navigation.cc
 *  @brief The ruler magnifies a span of frames. The navigator always shows the whole document.
 */
#include "v.h"
#include <algorithm>
#include <cmath>
#include <iterator>

namespace XOS::Sr3d::Detail {
float Timeline::Left() const {
    return Summary() ? 16.f : 140.f;
}

float Timeline::TimeWidth() const {
    return std::max(1.f, GetBounds().width() - Left() - 16);
}

float Timeline::X(float frame) const {
    return Left() + (frame - left_) * TimeWidth() / span_;
}

float Timeline::OverviewX(float frame) const {
    return Left() + frame * TimeWidth() / extent_;
}

int Timeline::Frame(float x) const {
    return std::clamp(int(std::round(left_ + (x - Left()) * span_ / TimeWidth())), 0, extent_);
}

float Timeline::LaneBottom() const {
    // Slide the content through the clip without shrinking its lanes or its curve scale.
    return std::max(kRows + kRow, std::min(height_, limit_) - kNavigator);
}

float Timeline::SummaryY() const {
    return (kRows + LaneBottom()) * .5f;
}

void Timeline::SetWindow(float left, float span, bool smooth) {
    goal_span_ = std::clamp(span, kMinSpan, float(extent_));
    goal_left_ = std::clamp(left, 0.f, extent_ - goal_span_);
    zooming_   = smooth && animate_ && (span_ != goal_span_ || left_ != goal_left_);
    if (zooming_) {
        zoom_start_ = Clock::now();
        zoom_left_  = left_;
        zoom_span_  = span_;
        SetFrameUpdatesEnabled(true);
    } else {
        left_ = goal_left_;
        span_ = goal_span_;
    }
    Invalidate();
}

void Timeline::Zoom(float x, float amount, bool smooth) {
    // Accumulate detents without making high resolution trackpad events chase a moving target.
    const float base   = smooth && zooming_ ? goal_span_ : span_;
    const float anchor = std::clamp((x - Left()) / TimeWidth(), 0.f, 1.f);
    const float next   = std::clamp(base * std::exp(amount), kMinSpan, float(extent_));
    SetWindow(left_ + anchor * (span_ - next), next, smooth);
}

void Timeline::AdvanceZoom(Clock::time_point now) {
    const float t =
        std::clamp(std::chrono::duration<float>(now - zoom_start_).count() / .14f, 0.f, 1.f);
    const float mix = 1 - (1 - t) * (1 - t) * (1 - t);
    left_           = std::lerp(zoom_left_, goal_left_, mix);
    span_           = std::lerp(zoom_span_, goal_span_, mix);
    zooming_        = t < 1;
}

void Timeline::Fit(bool selection) {
    if (!selection) {
        SetWindow(0, extent_, true);
        return;
    }
    int low = extent_, high = 0;
    for (const auto& [index, frame] : chosen_) {
        low  = std::min(low, frame);
        high = std::max(high, frame);
    }
    if (chosen_.empty()) {
        low = high = frame_;
    }
    const float span = std::max(kMinSpan, (high - low) * 1.2f);
    SetWindow((low + high - span) * .5f, span, true);
}

void Timeline::NavigatorDrag(float dx) {
    const float shift = dx * extent_ / TimeWidth();
    const float end   = initial_left_ + initial_span_;
    if (pressed_ == Target::NAV_LEFT) {
        const float left = std::clamp(initial_left_ + shift, 0.f, std::max(0.f, end - kMinSpan));
        SetWindow(left, end - left, false);
    } else if (pressed_ == Target::NAV_RIGHT) {
        SetWindow(initial_left_, std::min(initial_span_ + shift, extent_ - initial_left_), false);
    } else {
        SetWindow(nav_grab_left_ + shift, initial_span_, false);
    }
}

// Search within a screen-space radius, even when one pixel covers several frames.
int Timeline::NearestKey(float x, float y, float radius, bool all) const {
    int        result   = -1;
    const auto consider = [&](int f) {
        const auto distance = std::abs(X(f) - x);
        if (distance <= radius) {
            radius = distance;
            result = f;
        }
    };
    if (all) {
        const int last = Frame(x + radius);
        for (int f = Frame(x - radius); f <= last; ++f) {
            if (marks_[f]) {
                consider(f);
            }
        }
    } else {
        if (view_ == View::CURVES) {
            return CurveHit(x, y, radius).second;
        }
        const auto& keys  = Keys(Row(y));
        const auto  right = keys.lower_bound(Frame(x));
        if (right != keys.end()) {
            consider(right->first);
        }
        if (right != keys.begin()) {
            consider(std::prev(right)->first);
        }
    }
    return result;
}

int Timeline::ScrubFrame(float x, bool snap) const {
    const int key = snap ? NearestKey(x, 0, 10, true) : -1;
    return key >= 0 ? key : Frame(x);
}
}
