#pragma once

#include "ui/backend/frame-submission.h"
#include <algorithm>

namespace XOS::UI::Sample {

/** Partition one display-paced interval, excluding waits overlapped by the previous frame. */
struct FrameInterval {
    using Clock = std::chrono::steady_clock;
    Clock::duration before_request{}, wait{}, dispatch{}, draw{};
    std::optional<Clock::duration> delivery;

    static std::optional<FrameInterval> Measure(Clock::time_point previous, const FrameSubmission& frame) {
        if (!frame.display_paced_ || !frame.display_tick_ || previous >= frame.submitted_) return {};
        const auto& tick = *frame.display_tick_;
        auto cursor = previous;
        const auto advance = [&](Clock::time_point boundary) {
            const auto next = std::clamp(boundary, cursor, frame.submitted_);
            const auto elapsed = next - cursor;
            cursor = next;
            return elapsed;
        };
        FrameInterval result;
        result.before_request = advance(tick.requested_);
        result.wait = advance(tick.posted_.value_or(tick.received_));
        if (tick.posted_) result.delivery = advance(tick.received_);
        result.dispatch = advance(frame.draw_started_);
        result.draw = frame.submitted_ - cursor;
        return result;
    }
};

}
