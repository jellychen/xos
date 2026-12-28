/** @file preview.cc
 *  @brief Scene previews share the timeline. Test drops leave its playhead in place.
 */
#include "v.h"
#include <algorithm>
#include <cmath>

namespace XOS::Sr3d::Detail {
void Timeline::ObservePhysics(std::function<void(PreviewStatus)> observer) {
    observer_ = std::move(observer);
    if (observer_) {
        observer_(status_);
    }
}

void Timeline::ObserveDrop(std::function<void(const DropTrace&)> observer) {
    drop_observer_ = std::move(observer);
    if (drop_observer_) {
        drop_observer_(trace_);
    }
}

void Timeline::ClearDrop() {
    if (trace_.current_.last_ < 0 && trace_.previous_.last_ < 0) {
        return;
    }
    trace_ = {};
    older_ = {};
    if (drop_observer_) {
        drop_observer_(trace_);
    }
    NotifyPreview();
}

void Timeline::FinishDrop() {
    // Cancelling a partial run must not evict either completed comparison.
    if (trace_.current_.last_ != DropCurve::kTicks) {
        trace_ = {trace_.previous_, older_};
        if (drop_observer_) {
            drop_observer_(trace_);
        }
    }
    older_ = {};
    trial_ = -1;
}

void Timeline::NotifyPreview() {
    const auto current = failed_                                      ? PreviewStatus::FAILED
                         : baking_ >= 0                               ? PreviewStatus::BAKING
                         : trial_ >= 0                                ? PreviewStatus::DROPPING
                         : direction_                                 ? PreviewStatus::PLAYING
                         : sampled_                                   ? PreviewStatus::PAUSED
                         : trace_.current_.last_ == DropCurve::kTicks ? PreviewStatus::MEASURED
                                                                      : PreviewStatus::IDLE;
    if (status_ == current) {
        return;
    }
    status_ = current;
    if (auto bus = events_.lock()) {
        bus->Publish(current);
    }
    if (observer_) {
        observer_(status_);
    }
}

void Timeline::TogglePreview() {
    if (!ready_ || !simulation_.enabled_) {
        return;
    }
    if (direction_) {
        return Stop();
    }
    Play(1);
}

void Timeline::TryDrop() {
    if (trial_ >= 0) {
        return Stop();
    }
    if (!ready_ || !insertable_ || selected_.size() != 1 || !selected_.contains(active_) ||
        unsigned(active_) >= objects_.size() || !simulation_.enabled_ ||
        simulation_.gravity_[2] >= 0) {
        return;
    }
    const auto& object = std::as_const(objects_)[active_];
    if (!object.motion_.enabled_ || object.motion_.Baked() || object.motion_.body_ != 0) {
        return;
    }
    Stop();
    older_                  = trace_.previous_;
    trace_                  = {{}, trace_.current_};
    trace_.current_.launch_ = trace_.previous_.launch_;
    trial_                  = active_;
    SampleDrop(0, 0, animate_ ? 0.f : 1.f);
    drop_start_ = Clock::now();
    SetFrameUpdatesEnabled(true);
}

void Timeline::AdvanceDrop(Clock::time_point now) {
    constexpr double duration = 2.;
    const double     lift     = animate_ ? .14 : 0.;
    const double     settle   = animate_ ? .18 : 0.;
    const double     time =
        std::max(0., std::chrono::duration<double>(now - drop_start_).count()) - lift;
    if (time < 0) {
        // Decelerate to zero velocity exactly as the solver takes over.
        const float t = float(-time / lift);
        SampleDrop(0, 0, 1 - t * t * t);
    } else if (time < duration) {
        const double sample = time * DropCurve::kTicks / duration;
        const int    tick   = int(sample);
        if (tick > drop_tick_ || animate_) {
            SampleDrop(tick, animate_ ? float(sample - tick) : 0);
        }
    } else if (time < duration + settle) {
        const float t = float((time - duration) / settle);
        SampleDrop(DropCurve::kTicks, 0, 1 - t * t * (3 - 2 * t));
    } else {
        if (drop_tick_ < DropCurve::kTicks) {
            SampleDrop(DropCurve::kTicks);
        }
        Stop();
    }
}

void Timeline::SampleDrop(int tick, float fraction, float weight) {
    const auto previous = trace_.current_.last_;
    drop_tick_          = tick;
    failed_             = false;
    if (auto bus = events_.lock()) {
        // One second of physical samples is shown over two seconds of wall time.
        bus->Publish(SeekTimeline{
            tick,
            DropCurve::kTicks,
            false,
            simulation_,
            trial_,
            &failed_,
            &trace_.current_,
            fraction,
            weight});
    }
    if (failed_) {
        sampled_ = false;
        FinishDrop();
    } else if (drop_observer_ && trace_.current_.last_ != previous) {
        drop_observer_(trace_);
    }
    NotifyPreview();
}

void Timeline::ResetSample() {
    prepared_  = 1;
    presented_ = 0;
    sampled_ = refresh_ = failed_ = false;
    if (auto bus = events_.lock()) {
        bus->Publish(SeekTimeline{0, fps_, true});
    }
    NotifyPreview();
}

void Timeline::RestorePreview() {
    if (!ready_) {
        return;
    }
    if (status_ == PreviewStatus::MEASURED) {
        ClearDrop();
        return;
    }
    trial_ = -1;
    ClearDrop();
    subframe_ = 0;
    Stop();
    ResetSample();
    frame_ = 0;
    SetWindow(0, span_, animate_);
    Invalidate();
}

void Timeline::RefreshPreview() {
    // The dashboard must receive the edited scene before we sample its new bodies.
    if (ready_ && refresh_) {
        Seek(frame_, subframe_);
        if (direction_) {
            // Time spent rebuilding the world is not part of the preview.
            origin_ = frame_;
            start_time_ =
                Clock::now() - std::chrono::duration_cast<Clock::duration>(
                                   std::chrono::duration<double>(std::abs(subframe_) / fps_));
        }
    }
}
}
