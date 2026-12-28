#include "v.h"
#include "../base/base.h"
#include "app/sr3d/event/transform.h"
#include "components/ui/backend/key-event.h"
#include <algorithm>
#include <cmath>
#include <type_traits>
#include <utility>

namespace XOS::Sr3d::Detail {

Timeline::Timeline(const std::shared_ptr<WindowEvents>& events, std::function<void()> pin)
    : events_(events), pin_(std::move(pin)) {
    SetFrameUpdatesEnabled(false);
    SetAttribute("id", "timeline");
    SetAttribute("accessibility-label", Translate("@timeTitle"));
    SetClipToOutline(true);
    SetFocusable(true);
    SetAttribute("background", kPanel);
    SetAttribute("corner-radius", std::to_string(kPanelRadius));
    SetAuxiliaryDragEnabled(true);
    transform_ = events->Subscribe<TransformChanged>([this](const TransformChanged&) {
        sampled_ = false;
        Stop();
        ClearDrop();
    });
}

SkRect Timeline::Arrange(const SkRect& area, const State& state) {
    if (!sheet_ && (!state.ObjectViewport() || state.RepairActive()) && !sliding_) {
        return area;
    }
    limit_ = std::clamp(area.height() - 235, 108.f, 360.f);
    // Reserve the toolbar above the key lanes. Only the lanes capture timeline gestures.
    const float toolbar = sheet_ ? 34.f : 0.f;
    const float height =
        sheet_ ? sheet_->Height(limit_ - toolbar) : std::min(limit_, height_) * reveal_;
    EditLayout([&](YGNodeRef n) {
        YGNodeStyleSetPositionType(n, YGPositionTypeAbsolute);
        YGNodeStyleSetPosition(n, YGEdgeLeft, area.left());
        YGNodeStyleSetPosition(n, YGEdgeTop, area.bottom() - height);
        YGNodeStyleSetWidth(n, area.width());
        // Empty elements skip native frame callbacks. Keep a clipped, transparent
        // first pixel mounted until the opening animation has a drawable height.
        YGNodeStyleSetHeight(n, std::max(1.f, height));
    });
    return SkRect::MakeLTRB(
        area.left(),
        area.top(),
        area.right(),
        area.bottom() - height - toolbar - kPanelGap * reveal_);
}

void Timeline::Synchronize(const State& state) {
    if (state.rig_ && state.rig_->Posing() && state.rig_->tracks_) {
        if (!sheet_) {
            Stop();
            if (sampled_) {
                ResetSample();
            }
            sheet_.emplace(events_);
            ready_ = sliding_ = zooming_ = transitioning_ = false;
            pressed_ = hover_ = Target::NONE;
            reveal_           = 1;
            SetVisible(true);
            SetOpacity(1);
            SetFrameUpdatesEnabled(false);
        }
        sheet_->Sync(state.rig_);
        SetEnabled(!state.rig_->busy_);
        Invalidate();
        return;
    }
    if(sheet_) {
        sheet_.reset();
        mounted_=false;
    }
    const bool ready = state.ViewportReady() && !state.RepairActive() && state.menu_ == Menu::NONE;
    pinned_          = state.physics_pinned_;
    animate_         = state.animate_ && !GetWindowAppearance().reduced_motion_;
    if (!animate_) {
        if (zooming_) {
            SetWindow(goal_left_, goal_span_, false);
        }
        if (transitioning_) {
            SetHeight(to_, false);
        }
        if (subframe_ != 0 && sampled_ && has_motion_) {
            Seek(frame_);
        }
        subframe_ = 0;
        progress_ = 1;
    }
    if (!ready) {
        editing_ = Target::NONE;
        draft_.reset();
        digits_.clear();
        zooming_      = false;
        pulse_target_ = Target::NONE;
        progress_     = 1;
        heat_.fill(0);
        hint_alpha_ = 0;
        Stop();
        space_down_ = false;
        pressed_ = hover_ = Target::NONE;
        if (!state.ViewportReady() && (ready_ || sampled_)) {
            ResetSample();
        }
    }
    const bool show = state.ObjectViewport() && !state.RepairActive();
    if (!mounted_ || show != shown_ || (sliding_ && !animate_)) {
        shown_       = show;
        reveal_from_ = reveal_;
        slide_start_ = Clock::now();
        sliding_     = mounted_ && animate_ && reveal_ != float(show);
        mounted_     = true;
        if (!sliding_) {
            reveal_ = float(show);
        }
        SetVisible(show || sliding_);
        SetOpacity(std::min(1.f, reveal_ * 2));
        SetFrameUpdatesEnabled(
            sliding_ || transitioning_ || zooming_ || direction_ || trial_ >= 0 || baking_ >= 0 ||
            prepared_ < 1 || progress_ < 1);
    }
    SetEnabled(ready);
    ready_            = ready;
    const int  active = state.selected_objects_.contains(state.active_) ? state.active_ : -1;
    const bool selectionChanged = active != active_ || state.selected_objects_ != selected_;
    if (selectionChanged || state.objects_.size() != objects_.size()) {
        chosen_.clear();
        focus_axis_ = solo_ = -1;
        scroll_             = 0;
    }
    const bool timing      = simulation_.range_ != state.simulation_.range_;
    const bool rateChanged = simulation_.range_.fps_ != state.simulation_.range_.fps_;
    if (timing) {
        Stop();
        simulation_.range_ = state.simulation_.range_;
        start_             = simulation_.range_.start_;
        end_               = simulation_.range_.end_;
        fps_               = simulation_.range_.fps_;
    }
    const bool settings  = simulation_ != state.simulation_ || rateChanged;
    simulation_          = state.simulation_;
    const bool changed   = objects_ != state.objects_;
    const bool sameScene = objects_.size() == state.objects_.size();
    const bool valid     = sameScene && unsigned(active) < objects_.size();
    const bool motionEdit =
        changed && valid &&
        std::as_const(objects_)[active].motion_ != state.objects_[active].motion_;
    const bool physicsEdit = sameScene && (settings || motionEdit);
    const bool sameTrack   = valid && state.objects_[active].motion_.keys_ ==
                                        std::as_const(objects_)[active].motion_.keys_;
    if (baking_ >= 0 && (changed || settings || selectionChanged || !state.Single())) {
        Stop();
    }
    if (trial_ >= 0 &&
        (changed || settings || selectionChanged || !state.Single() || !state.Movable(trial_))) {
        Stop();
    }
    if (selectionChanged || !sameTrack || !state.Movable(active) || !state.Single() ||
        !simulation_.enabled_ || simulation_.gravity_[2] >= 0 ||
        (changed &&
         (!motionEdit || !state.objects_[active].motion_.enabled_ ||
          state.objects_[active].motion_.body_ != 0 || state.objects_[active].motion_.Baked()))) {
        ClearDrop();
    }
    active_   = active;
    selected_ = state.selected_objects_;
    objects_  = state.objects_;
    if (changed || rows_.empty()) {
        rows_.clear();
        marks_.fill(false);
        last_key_           = 0;
        const auto& objects = objects_;
        for (size_t i = 0; i < objects.size(); ++i) {
            const auto& obj = objects[i];
            if (obj.reference_ || obj.hidden_) {
                continue;
            }
            rows_.push_back(int(i));
            if (obj.motion_.Baked()) {
                last_key_ = std::max(last_key_, obj.motion_.baked_->rbegin()->first);
            }
            for (const auto& [key, pose] : Keys(int(i))) {
                marks_[key] = true;
                last_key_   = std::max(last_key_, key);
            }
        }
        std::erase_if(chosen_, [&](const auto& id) { return !Keys(id.first).contains(id.second); });
        scroll_ =
            std::clamp(scroll_, 0.f, std::max(0.f, kRows + kRow * rows_.size() - LaneBottom()));
    }
    if (selectionChanged || motionEdit || !sameScene || (changed && !valid)) {
        RefreshGraph();
        if (selectionChanged || !sameScene) {
            RevealChannel();
        }
    }
    if (changed || timing) {
        ResizeDomain();
    }
    if (changed || settings) {
        has_motion_ = std::ranges::any_of(rows_, [&](int row) {
            const auto& object = std::as_const(objects_)[row];
            if (object.version_ && object.version_->rig_) return true;
            const auto& m = object.motion_;
            if (m.Baked()) {
                return m.baked_->size() > 1;
            }
            if (simulation_.enabled_ && m.enabled_ && m.body_ != 2) {
                return m.body_ == 0;
            }
            return m.keys_ && m.keys_->size() > 1;
        });
    }
    if (changed || selectionChanged) {
        selected_marks_.fill(false);
        insertable_ = false;
        for (int i : selected_) {
            if (unsigned(i) >= state.objects_.size() || !state.Movable(i) ||
                state.objects_[i].reference_ || state.objects_[i].motion_.Baked()) {
                continue;
            }
            insertable_ = true;
            for (const auto& [key, pose] : Keys(i)) {
                selected_marks_[key] = true;
            }
        }
    }
    if (ready_ && (changed || settings)) {
        const bool reapply = sampled_ && physicsEdit;
        if (reapply && direction_ && simulation_.enabled_ && has_motion_ &&
            (!changed || sameTrack)) {
            // Keep the running transport and hidden gizmo stable through live inspector edits.
            if (auto bus = events_.lock()) {
                bus->Publish(SeekTimeline{0, fps_, true});
            }
        } else {
            subframe_ = 0;
            Stop();
            ResetSample();
        }
        refresh_ = reapply;
    }
    Range();
    Invalidate();
}

void Timeline::Resize(float height) {
    height_ = std::round(height);
    scroll_ = std::min(scroll_, std::max(0.f, kRows + kRow * rows_.size() - LaneBottom()));
    EditLayout([this](YGNodeRef n) {
        YGNodeStyleSetHeight(n, std::max(1.f, std::min(limit_, height_) * reveal_));
    });
    Invalidate();
}

void Timeline::SetHeight(float height, bool animate) {
    from_          = height_;
    to_            = std::min(height, limit_);
    transition_    = Clock::now();
    transitioning_ = animate && animate_ && from_ != to_;
    if (!transitioning_) {
        Resize(to_);
    }
    SetFrameUpdatesEnabled(
        sliding_ || transitioning_ || zooming_ || direction_ || trial_ >= 0 || baking_ >= 0 ||
        prepared_ < 1 || progress_ < 1);
}

void Timeline::ChangeView(View view) {
    if (view == View::CURVES) {
        std::erase_if(chosen_, [this](const KeyId& id) { return id.first != active_; });
    }
    if (view_ != view && focus_axis_ >= 0) {
        FocusAxis(-1);
    }
    view_   = view;
    folded_ = false;
    solo_   = -1;
    RefreshGraph();
    RevealChannel();
    Range();
    SetHeight(OpenHeight(), true);
    Invalidate();
}

std::string_view Timeline::Hint() const {
    switch (hover_) {
    case Target::AXIS_X:
    case Target::AXIS_Y:
    case Target::AXIS_Z:
        return int(hover_) - int(Target::AXIS_X) == solo_ ? "@timeShowAll" : "@timeSolo";
    case Target::VIEW:      return Summary() || folded_ ? "@timeTracks" : "@timeSummary";
    case Target::NAV_LEFT:
    case Target::NAV_RIGHT: return "@timeZoom";
    case Target::NAV_PAN:   return span_ < extent_ ? "@timePan" : "@timeZoom";
    case Target::KEY:
        if (view_ == View::CURVES) {
            return AxisLocked() ? "@timeLocked" : "@timeCurveMove";
        }
        return active_ >= 0 ? "@timeOpenCurve" : "@timeKey";
    case Target::START:
    case Target::END:
    case Target::FRAME:         return "@timeNumber";
    case Target::AUTO_KEY:      return auto_key_ ? "@timeAutoStop" : "@timeAuto";
    case Target::EASING:        return Channel() < 0 ? "@timeEaseHint" : "@timeSegmentHint";
    case Target::TANGENT_LEFT:
    case Target::TANGENT_RIGHT: return "@timeHandle";
    case Target::VALUE:         return "@timeValue";
    case Target::BEZIER:        return "@timeAutoHandle";
    case Target::LINK:          return linked_ ? "@timeFree" : "@timeLink";
    case Target::LOCK:          return AxisLocked() ? "@timeUnlock" : "@timeLock";
    case Target::MUTE:          return AxisMuted(focus_axis_) ? "@timeUnmute" : "@timeMute";
    case Target::SCALE_LEFT:
    case Target::SCALE_RIGHT:   return "@timeStretch";
    case Target::INSERT:
        if (insertable_) {
            return "@timeInsert";
        }
        return unsigned(active_) < objects_.size() && objects_[active_].motion_.Baked()
                   ? "@timeUnbakeHint"
                   : "@timeSelect";
    case Target::PHYSICS:  return pinned_ ? "@timePhysicsUnpin" : "@timePhysicsPin";
    case Target::FIRST:    return "@timeFirst";
    case Target::LAST:     return "@timeLast";
    case Target::PREVIOUS: return "@timePrev";
    case Target::NEXT:     return "@timeNext";
    case Target::PLAY:     return direction_ > 0 ? "@timePause" : "@timePlay";
    case Target::BACK:     return direction_ < 0 ? "@timePause" : "@timeBack";
    case Target::ERASE:    return "@timeDelete";
    case Target::FOLD:     return folded_ ? "@expandSection" : "@collapseSection";
    default:               return {};
    }
}

/** @brief Use the display clock only while hover, key feedback or playback is active. */
void Timeline::Feedback(Target hover, bool press) {
    if (hover_ == hover && !press) {
        return;
    }
    hover_       = hover;
    hover_since_ = Clock::now();
    hint_alpha_  = !animate_ && !Hint().empty() ? 1.f : 0.f;
    if (press) {
        pulse_target_ = hover;
        progress_     = animate_ ? 0.f : 1.f;
        pulse_        = Clock::now();
    }
    if (animate_) {
        highlight_ = Clock::now();
        SetFrameUpdatesEnabled(true);
    } else {
        heat_.fill(0);
        heat_[size_t(hover_)] = 1;
    }
    Invalidate();
}

void Timeline::Stop() {
    pan_speed_ = 0;
    if (prepared_ < 1) {
        prepared_ = 1;
        frame_    = std::clamp(presented_, 0, extent_);
        subframe_ = 0;
    }
    if (baking_ >= 0) {
        baking_ = -1;
        capture_.clear();
    }
    const bool snap = sampled_ && has_motion_ && subframe_ != 0;
    direction_      = 0;
    subframe_       = 0;
    if (trial_ >= 0) {
        FinishDrop();
        if (sampled_) {
            Seek(frame_);
        } else {
            ResetSample();
        }
    } else if (snap) {
        Seek(frame_);
    }
    NotifyPreview();
    SetFrameUpdatesEnabled(sliding_ || transitioning_ || zooming_ || progress_ < 1);
    Invalidate();
}

void Timeline::Seek(int frame, float subframe) {
    if (trial_ >= 0) {
        FinishDrop();
    }
    refresh_  = false;
    failed_   = false;
    subframe_ = subframe;
    if (!direction_) {
        zooming_ = false;
    }
    frame_ = std::clamp(frame, 0, extent_);
    if (frame_ < left_) {
        left_ = float(frame_);
    }
    if (frame_ > left_ + span_) {
        left_ = frame_ - span_;
    }
    SampleFrame();
}

void Timeline::SampleFrame() {
    prepared_ = 1;
    if (auto bus = events_.lock()) {
        SeekTimeline request{frame_, fps_, false, simulation_, -1, &failed_, nullptr, subframe_};
        request.prepared_ = &prepared_;
        bus->Publish(request);
        if (!failed_ && prepared_ < 1) {
            SetFrameUpdatesEnabled(true);
            NotifyPreview();
            Invalidate();
            return;
        }
        prepared_  = 1;
        presented_ = frame_;
        sampled_   = !failed_;
        if (failed_) {
            direction_ = 0;
            subframe_  = 0;
        }
    }
    NotifyPreview();
    Invalidate();
}

void Timeline::Play(int direction) {
    if (baking_ >= 0) {
        Stop();
    }
    if (direction == direction_) {
        return Stop();
    }
    direction_ = direction;
    origin_    = std::clamp(frame_, start_, end_);
    if (direction > 0 && origin_ == end_) {
        origin_ = start_;
    }
    if (direction < 0 && origin_ == start_) {
        origin_ = end_;
    }
    Seek(origin_);
    start_time_ = Clock::now();
    SetFrameUpdatesEnabled(true);
}

/** @brief Sample the display clock directly. Never accumulate rounded frame durations. */
bool Timeline::OnFrame(Clock::time_point now) {
    if (zooming_) {
        AdvanceZoom(now);
    }
    if (transitioning_) {
        const float t =
            std::clamp(std::chrono::duration<float>(now - transition_).count() / .16f, 0.f, 1.f);
        Resize(std::lerp(to_, from_, (1 - t) * (1 - t) * (1 - t)));
        transitioning_ = t < 1;
    }
    if (sliding_) {
        const float target  = float(shown_);
        const float seconds = (shown_ ? .22f : .17f) * std::sqrt(std::abs(target - reveal_from_));
        const float t       = std::clamp(
            std::chrono::duration<float>(now - slide_start_).count() / seconds, 0.f, 1.f);
        // Reveal the leading edge while clipping the lower rows against the status bar.
        const float eased = shown_ ? 1 - (1 - t) * (1 - t) * (1 - t) : t * t * (3 - 2 * t);
        reveal_           = std::lerp(reveal_from_, target, eased);
        sliding_          = t < 1;
        SetOpacity(std::min(1.f, reveal_ * 2));
        Resize(height_);
        if (!sliding_ && !shown_) {
            SetVisible(false);
        }
    }
    const bool edgeScrolling = EdgeScroll(now);
    if (baking_ >= 0) {
        AdvanceBake();
    }
    if (trial_ >= 0) {
        AdvanceDrop(now);
    }
    if (prepared_ < 1) {
        // Retargeting replaces the pending request. Preserve navigation and the playback clock.
        if (!edgeScrolling) {
            SampleFrame();
        }
        if (direction_ && prepared_ == 1) {
            origin_     = frame_;
            start_time_ = now - std::chrono::duration_cast<Clock::duration>(
                                    std::chrono::duration<double>(std::abs(subframe_) / fps_));
        }
    } else if (direction_) {
        const double position =
            std::max(0., std::chrono::duration<double>(now - start_time_).count() * fps_);
        const int elapsed = int(position);
        const int length  = end_ - start_ + 1;
        int       next    = origin_ + elapsed * direction_;
        if (loop_) {
            next = start_ + ((next - start_) % length + length) % length;
        } else if (next < start_ || next > end_) {
            next = std::clamp(next, start_, end_);
            Stop();
        }
        const bool  boundary = direction_ > 0 ? next == end_ : next == start_;
        const float fraction = animate_ && !boundary ? float(position - elapsed) * direction_ : 0;
        if (frame_ != next || (has_motion_ && fraction != subframe_)) {
            Seek(next, fraction);
        } else {
            subframe_ = fraction;
        }
        if (!zooming_ && direction_) {
            const float visible = frame_ + subframe_;
            left_               = std::clamp(
                left_, std::max(0.f, visible - span_), std::min(visible, extent_ - span_));
        }
    }
    bool        fading  = false;
    const auto  seconds = std::chrono::duration<float>(now - highlight_).count();
    const float step    = std::clamp(seconds * 11.f, 0.f, 1.f);
    highlight_          = now;
    for (size_t i = 1; i < heat_.size(); ++i) {
        float target = i == size_t(hover_) ? 1.f : 0.f;
        heat_[i] += std::clamp(target - heat_[i], -step, step);
        fading |= heat_[i] != target;
    }
    if (progress_ < 1) {
        progress_ = std::clamp(std::chrono::duration<float>(now - pulse_).count() / .22f, 0.f, 1.f);
    }
    if (animate_ && pressed_ == Target::NONE && !Hint().empty()) {
        const float age = std::chrono::duration<float>(now - hover_since_).count();
        hint_alpha_     = std::clamp((age - .28f) / .10f, 0.f, 1.f);
        fading |= hint_alpha_ < 1;
    }
    const bool more = prepared_ < 1 || pan_speed_ != 0 || baking_ >= 0 || edgeScrolling ||
                      sliding_ || transitioning_ || zooming_ || direction_ || trial_ >= 0 ||
                      fading || progress_ < 1;
    SetFrameUpdatesEnabled(more);
    if (!more) {
        Invalidate();
    }
    return more;
}

const MotionKeys& Timeline::Keys(int index) const {
    static const MotionKeys empty;
    if (unsigned(index) >= objects_.size()) {
        return empty;
    }
    if (objects_[index].motion_.Baked()) {
        return empty;
    }
    const auto& keys = objects_[index].motion_.keys_;
    return keys ? *keys : empty;
}

void Timeline::Insert() {
    if (!insertable_ || AxisLocked()) {
        return;
    }
    Stop();
    const auto bus = events_.lock();
    if (!bus) {
        return;
    }
    EditMotion edit;
    chosen_.clear();
    for (int i : selected_) {
        if (!MovableKey(i) || (Channel() >= 0 && i != active_)) {
            continue;
        }
        bus->Publish(ReadMotionPose{
            i, [&](MotionPose pose) {
                const auto& motion = std::as_const(objects_)[i].motion_;
                if (motion.curves_ || Channel() >= 0) {
                    auto next =
                        std::make_shared<MotionCurves>(motion.curves_ ? *motion.curves_ : *graph_);
                    bool wrote = false;
                    for (int c = 0; c < 9; ++c) {
                        if ((Channel() >= 0 && Channel() != c) || next->Locked(c)) {
                            continue;
                        }
                        next->channels_[c][frame_].value_ = pose[c];
                        wrote                             = true;
                    }
                    if (!wrote) {
                        return;
                    }
                    edit.curves_[i] = std::move(next);
                } else {
                    edit.tracks_[i]         = Keys(i);
                    edit.tracks_[i][frame_] = pose;
                }
                chosen_.emplace(i, frame_);
            }});
    }
    if (!edit.tracks_.empty() || !edit.curves_.empty()) {
        bus->Publish(edit);
        Seek(frame_);
        Feedback(hover_, true);
        pulse_target_ = Target::INSERT;
    }
    Invalidate();
}

/** Validate the entire move before replacing any key. Never overwrite a neighbor. */
void Timeline::Commit(bool erase, int copyStep) {
    if (chosen_.empty() || AxisLocked()) {
        return;
    }
    EditMotion      edit;
    std::set<KeyId> next;
    const int       channel = Channel();
    for (auto begin = chosen_.begin(); begin != chosen_.end();) {
        const int i = begin->first;
        if (!MovableKey(i) || (channel >= 0 && i != active_)) {
            return;
        }
        const auto end = chosen_.upper_bound({i, kLastFrame});
        // Erase all sources in this channel first. This permits a move onto another
        // selected frame but never onto a stationary key in the same channel.
        auto apply = [&](auto& line) {
            using Value = typename std::remove_reference_t<decltype(line)>::mapped_type;
            std::vector<std::pair<int, Value>> moved;
            for (auto it = begin; it != end; ++it) {
                const int f    = it->second;
                auto      knot = line.find(f);
                if (knot == line.end()) {
                    continue;
                }
                if (!erase) {
                    const int dest = copyStep ? f + copyStep : Moved(f);
                    if (unsigned(dest) > unsigned(copyStep ? kLastFrame : extent_)) {
                        return false;
                    }
                    auto value = knot->second;
                    if constexpr (std::is_same_v<Value, CurveKnot>) {
                        if (channel >= 0 && !copyStep && axis_ >= 0) {
                            value.value_ += dy_;
                            if (!std::isfinite(value.value_)) {
                                return false;
                            }
                            if (property_ == 2) {
                                value.value_ = std::max(.001f, value.value_);
                            }
                        }
                    }
                    moved.emplace_back(dest, value);
                    next.emplace(i, dest);
                }
                if (!copyStep) {
                    line.erase(knot);
                }
            }
            for (auto& [dst, value] : moved) {
                if (!line.emplace(dst, value).second) {
                    return false;
                }
            }
            return true;
        };
        const auto& motion = std::as_const(objects_)[i].motion_;
        if (motion.curves_ || channel >= 0) {
            const auto& source = motion.curves_ ? *motion.curves_ : *graph_;
            auto        result = std::make_shared<MotionCurves>(source);
            for (int c = 0; c < 9; ++c) {
                if ((channel >= 0 && channel != c) || result->Locked(c)) {
                    continue;
                }
                if (!apply(result->channels_[c])) {
                    return;
                }
            }
            if (*result != source) {
                edit.curves_[i] = std::move(result);
            }
        } else {
            auto& keys = edit.tracks_[i] = Keys(i);
            if (!apply(keys)) {
                return;
            }
        }
        begin = end;
    }
    if (edit.tracks_.empty() && edit.curves_.empty()) {
        return;
    }
    int target = erase ? frame_ : Moved(frame_);
    if (copyStep) {
        int low, high;
        SelectionBounds(low, high);
        target = low + copyStep;
        if (high + copyStep > extent_) {
            edit.range_ = PlayRange{start_, high + copyStep, fps_};
        }
    }
    if (auto bus = events_.lock()) {
        chosen_ = std::move(next);
        bus->Publish(edit);
        Seek(target);
    }
}

void Timeline::Click(Target target) {
    switch (target) {
    case Target::VIEW: ChangeView(Summary() || folded_ ? View::TRACKS : View::SUMMARY); break;
    case Target::MODE: ChangeView(view_ == View::TRACKS ? View::CURVES : View::TRACKS); break;
    case Target::PROPERTY:
        property_ = (property_ + 1) % 3;
        chosen_.clear();
        FocusAxis(solo_);
        Range();
        break;
    case Target::AXIS_X:
    case Target::AXIS_Y:
    case Target::AXIS_Z: {
        const int channel = int(target) - int(Target::AXIS_X);
        solo_             = solo_ == channel ? -1 : channel;
        FocusAxis(solo_);
        Range();
        break;
    }
    case Target::AUTO_KEY: auto_key_ = !auto_key_; break;
    case Target::EASING:   CycleEasing(); break;
    case Target::VALUE:
        if (PointFrame() >= 0 && !AxisLocked()) {
            Stop();
            editing_ = target;
        }
        break;
    case Target::BEZIER: SetInterpolation(Easing::BEZIER, true); break;
    case Target::LINK:   linked_ = !linked_; break;
    case Target::LOCK:   ToggleAxis(true); break;
    case Target::MUTE:   ToggleAxis(false); break;
    case Target::LOOP:   loop_ = !loop_; break;
    case Target::FPS:
        Stop();
        fps_ = fps_ == 24 ? 30 : fps_ == 30 ? 60 : 24;
        CommitRange();
        Seek(frame_);
        break;
    case Target::PHYSICS:
        if (pin_) {
            pin_();
        }
        break;
    case Target::INSERT: Insert(); break;
    case Target::ERASE:  Commit(true); break;
    case Target::BACK:   Play(-1); break;
    case Target::PLAY:   Play(1); break;
    case Target::FIRST:
        Stop();
        Seek(start_);
        break;
    case Target::LAST:
        Stop();
        Seek(end_);
        break;
    case Target::PREVIOUS:
    case Target::NEXT:     {
        Stop();
        const int step = target == Target::NEXT ? 1 : -1;
        int       f    = frame_ + step;
        while (f >= start_ && f <= end_ &&
               !(Channel() >= 0 ? Curve(focus_axis_).contains(f) : marks_[f])) {
            f += step;
        }
        Seek(std::clamp(f, start_, end_));
        break;
    }
    case Target::FOLD:
        folded_ = !folded_;
        SetHeight(folded_ ? kBar : OpenHeight(), true);
        break;
    default: break;
    }
    Invalidate();
}

bool Timeline::RigSelection(RigOp op) {
    return sheet_ && sheet_->Selection(op);
}

bool Timeline::RigShortcut(const UI::KeyEvent& key) {
    if (sheet_ && (over_rig_ || sheet_->Modal()) && sheet_->Key(key)) {
        Invalidate();
        return true;
    }
    return false;
}

bool Timeline::Shortcut(const UI::KeyEvent& key) {
    if (!ready_) {
        return false;
    }
    if (key.symbol_ == ' ' && !key.pressed_) {
        space_down_ = false;
    }
    if ((trial_ >= 0 || baking_ >= 0 || prepared_ < 1) && key.pressed_ &&
        (key.symbol_ == 27 || key.symbol_ == 0xff1b || key.symbol_ == ' ')) {
        Stop();
        space_down_ = key.symbol_ == ' ';
        return true;
    }
    if (HasActiveKeyboardFocus() && key.pressed_ && !key.alt_ && OnKeyInput(key)) {
        return true;
    }
    if (key.control_ || key.super_ || key.alt_ || !key.pressed_) {
        return false;
    }
    if (key.symbol_ == ' ') {
        if (!space_down_) {
            if (direction_) {
                Stop();
            } else {
                Play(key.shift_ ? -1 : 1);
            }
        }
        space_down_ = true;
        return true;
    }
    if (key.symbol_ == 'i' || key.symbol_ == 'I') {
        Insert();
        return true;
    }
    return false;
}

bool Timeline::OnKeyInput(const UI::KeyEvent& key) {
    if (!ready_ || !key.pressed_ || key.control_ || key.super_) {
        return false;
    }
    if (NumberInput(key)) {
        return true;
    }
    if (pressed_ != Target::NONE) {
        if (key.symbol_ == 0xff1b || key.symbol_ == 27) {
            CancelGesture();
        } else if (pressed_ == Target::KEY && Channel() >= 0) {
            const auto code = key.symbol_;
            const auto axis = code == 'x' || code == 'X'   ? Constraint::TIME
                              : code == 'y' || code == 'Y' ? Constraint::VALUE
                                                           : Constraint::FREE;
            if (axis != Constraint::FREE) {
                constraint_ = constraint_ == axis ? Constraint::FREE : axis;
                DragKeys(cursor_.x(), cursor_.y(), free_drag_);
                Invalidate();
            }
        }
        return true;
    }
    switch (key.symbol_) {
    case 'v':
    case 'V':
        if (Channel() < 0) {
            return false;
        }
        SetInterpolation(Easing::BEZIER, true);
        break;
    case 't':
    case 'T':
        if (view_ != View::CURVES) {
            return false;
        }
        CycleEasing();
        break;
    case 'd':
    case 'D':
        if (!key.shift_ || chosen_.empty()) {
            return false;
        }
        Duplicate();
        break;
    case 0xff50:
    case 0xf729: Fit(false); break;
    case 'f':
    case 'F':    Fit(true); break;
    case 0xff51:
    case 0xf702:
        Stop();
        if (key.shift_) {
            Click(Target::PREVIOUS);
        } else {
            Seek(frame_ - 1);
        }
        break;
    case 0xff53:
    case 0xf703:
        Stop();
        if (key.shift_) {
            Click(Target::NEXT);
        } else {
            Seek(frame_ + 1);
        }
        break;
    case 0xff08:
    case 0xffff:
    case 127:
        if (chosen_.empty()) {
            return false;
        }
        Commit(true);
        break;
    case 27:
    case 0xff1b:
        Stop();
        if (chosen_.empty() && Channel() >= 0) {
            FocusAxis(-1);
            solo_ = -1;
            Range();
        }
        chosen_.clear();
        pressed_ = Target::NONE;
        break;
    case 'a':
    case 'A':
        if (Channel() >= 0) {
            for (const auto& [f, k] : Curve(focus_axis_)) {
                chosen_.emplace(active_, f);
            }
            break;
        }
        for (int i : rows_) {
            if ((view_ == View::CURVES && i != active_) || std::as_const(objects_)[i].locked_) {
                continue;
            }
            for (const auto& [f, p] : Keys(i)) {
                chosen_.emplace(i, f);
            }
        }
        break;
    default: return false;
    }
    Invalidate();
    return true;
}
}
