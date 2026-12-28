/** @file animation.cc
 *  @brief Document timing, automatic key recording and reversible physics takes.
 */
#include "v.h"
#include "app/sr3d/historical/items/transform.h"
#include "components/ui/backend/key-event.h"
#include "components/ui/backend/text-input-event.h"
#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <utility>

namespace XOS::Sr3d::Detail {
namespace {
MotionPose Pose(const SavedTransform& item) {
    const auto& p = item.position_;
    const auto& r = item.rotation_;
    const auto& s = item.scale_;
    return {p[0], p[1], p[2], r[0], r[1], r[2], s[0], s[1], s[2]};
}
}

void Timeline::RecordKeys(TransformItem& item, State& next) {
    if (!auto_key_ || !ready_ || direction_ || trial_ >= 0 || baking_ >= 0 ||
        !next.ViewportReady() || next.RepairActive()) {
        return;
    }
    // Append the key changes to the very same undo item as the transform.
    for (size_t n = 0; n < std::min(item.before_.size(), item.after_.size()); ++n) {
        const auto& before = item.before_[n];
        const auto& after  = item.after_[n];
        const int   i      = before.index_;
        if (i != after.index_ || !next.Movable(i) || !next.selected_objects_.contains(i) ||
            before == after) {
            continue;
        }
        const auto& object = std::as_const(next.objects_)[i];
        const auto& motion = object.motion_;
        if (object.reference_ || motion.Baked() || (motion.enabled_ && motion.body_ != 2)) {
            continue;
        }
        const auto from = Pose(before), to = Pose(after);
        auto       curves  = motion.curves_ ? std::make_shared<MotionCurves>(*motion.curves_)
                             : motion.keys_
                                 ? std::make_shared<MotionCurves>(MotionCurves::FromPoses(*motion.keys_))
                                 : std::make_shared<MotionCurves>();
        bool       changed = false;
        for (int c = 0; c < 9; ++c) {
            if (from[c] == to[c] || curves->Locked(c)) {
                continue;
            }
            auto& line = curves->channels_[c];
            if (line.empty() && frame_ > 0) {
                line[0].value_ = from[c];
            }
            if (line.contains(frame_) && line.at(frame_).value_ == to[c]) {
                continue;
            }
            line[frame_].value_ = to[c];
            changed             = true;
        }
        if (!changed || !curves->Valid()) {
            continue;
        }
        auto keys = curves->Frames(motion.easing_);
        item.keys_.push_back({i, motion.keys_, keys, motion.curves_, curves});
        auto& updated   = next.objects_[i].motion_;
        updated.keys_   = std::move(keys);
        updated.curves_ = std::move(curves);
    }
    if (!item.keys_.empty()) {
        Feedback(hover_, true);
        pulse_target_ = Target::INSERT;
    }
}

void Timeline::ResizeDomain() {
    const int extent = std::max({kDefaultEnd, end_, last_key_});
    if (extent == extent_) {
        return;
    }
    const bool all = span_ >= extent_ - .01f;
    extent_        = extent;
    SetWindow(all ? 0 : left_, all ? float(extent_) : span_, false);
    if (frame_ > extent_) {
        Seek(extent_);
    }
}

void Timeline::CommitRange() {
    ResizeDomain();
    const PlayRange range{start_, end_, fps_};
    if (range == simulation_.range_ || !range.Valid()) {
        return;
    }
    EditMotion edit;
    edit.range_ = range;
    if (auto bus = events_.lock()) {
        bus->Publish(edit);
    }
}

void Timeline::OnFocusChanged(bool focused) {
    UI::Element::OnFocusChanged(focused);
    if (!focused) {
        space_down_ = false;
        editing_    = Target::NONE;
        digits_.clear();
        Invalidate();
    }
}

// AppKit sends control keys to the focused element as editing commands.
bool Timeline::OnTextInput(const UI::TextInputEvent& event) {
    if (!ready_ || event.type_ != UI::TextInputEvent::Type::COMMAND) {
        return false;
    }
    using Cmd = UI::TextCommand;
    UI::KeyEvent key{.pressed_ = true, .shift_ = event.extend_};
    switch (event.command_) {
    case Cmd::LEFT:           key.symbol_ = 0xff51; break;
    case Cmd::RIGHT:          key.symbol_ = 0xff53; break;
    case Cmd::HOME:           key.symbol_ = 0xff50; break;
    case Cmd::ENTER:          key.symbol_ = 13; break;
    case Cmd::ESCAPE:         key.symbol_ = 27; break;
    case Cmd::BACKSPACE:      key.symbol_ = 0xff08; break;
    case Cmd::DELETE_FORWARD: key.symbol_ = 127; break;
    case Cmd::ACTIVATE:       {
        key.symbol_        = ' ';
        const bool handled = Shortcut(key);
        key.pressed_       = false;
        Shortcut(key);
        return handled;
    }
    default: return false;
    }
    return OnKeyInput(key);
}

bool Timeline::NumberInput(const UI::KeyEvent& key) {
    if (editing_ == Target::NONE) {
        return false;
    }
    auto code = key.symbol_;
    if (code >= 0xffb0 && code <= 0xffb9) {
        code = '0' + code - 0xffb0;
    }
    if (editing_ == Target::VALUE &&
        (code == '-' || code == '.' || code == 0xffae || code == 0xffad)) {
        if (code == '-' || code == 0xffad) {
            if (digits_.starts_with('-')) {
                digits_.erase(0, 1);
            } else {
                digits_.insert(0, 1, '-');
            }
        } else if (digits_.find('.') == std::string::npos && digits_.size() < 9) {
            digits_.push_back('.');
        }
    } else if (code >= '0' && code <= '9') {
        if (digits_.size() < (editing_ == Target::VALUE ? 9 : 4)) {
            digits_.push_back(char(code));
        }
    } else if (code == 8 || code == 127 || code == 0xff08) {
        if (!digits_.empty()) {
            digits_.pop_back();
        }
    } else {
        const auto field = std::exchange(editing_, Target::NONE);
        if ((code == 10 || code == 13 || code == 0xff0d || code == 0xff8d) && !digits_.empty()) {
            if (field == Target::VALUE) {
                char*       end    = nullptr;
                const float number = std::strtof(digits_.c_str(), &end);
                if (end == digits_.c_str() + digits_.size()) {
                    SetValue(number);
                }
                digits_.clear();
                Invalidate();
                return true;
            }
            int value = 0;
            std::from_chars(digits_.data(), digits_.data() + digits_.size(), value);
            if (field == Target::FRAME) {
                Seek(std::min(extent_, value));
            } else {
                if (field == Target::START) {
                    start_ = std::min(value, end_ - 1);
                } else {
                    end_ = std::clamp(value, start_ + 1, kLastFrame);
                }
                CommitRange();
            }
        } else if (code != 27 && code != 0xff1b) {
            digits_.clear();
            Invalidate();
            return false;
        }
        digits_.clear();
    }
    Invalidate();
    return true;
}

bool Timeline::MovableKey(int i) const {
    if (unsigned(i) >= objects_.size()) {
        return false;
    }
    const auto& o = objects_[i];
    return !o.locked_ && !o.hidden_ && !o.reference_ && !o.motion_.Baked();
}

Easing Timeline::TrackEasing() const {
    return unsigned(active_) < objects_.size() ? objects_[active_].motion_.easing_ : Easing::LINEAR;
}

std::string_view Timeline::EasingLabel() const {
    switch (SegmentMode()) {
    case Easing::BEZIER: return "@timeBezier";
    case Easing::SMOOTH: return "@timeSmooth";
    case Easing::IN:     return "@timeEaseIn";
    case Easing::OUT:    return "@timeEaseOut";
    case Easing::HOLD:   return "@timeHold";
    default:             return "@timeLinear";
    }
}

void Timeline::CycleEasing() {
    if (view_ != View::CURVES || !MovableKey(active_)) {
        return;
    }
    if (Channel() >= 0) {
        SetInterpolation(Easing((unsigned(SegmentMode()) + 1) % 6), false);
        return;
    }
    Stop();
    EditMotion edit;
    edit.easing_[active_] = Easing((unsigned(TrackEasing()) + 1) % 5);
    if (const auto& source = std::as_const(objects_)[active_].motion_.curves_) {
        auto next = std::make_shared<MotionCurves>(*source);
        // A locked channel keeps its previous interpolation, even if the default changes.
        for (int c = 0; c < 9; ++c) {
            if (!next->Locked(c)) {
                continue;
            }
            for (auto& [f, k] : next->channels_[c]) {
                if (k.mode_ == Easing::INHERIT) {
                    k.mode_ = TrackEasing();
                }
            }
        }
        edit.curves_[active_] = std::move(next);
    }
    if (auto bus = events_.lock()) {
        bus->Publish(edit);
    }
    Seek(frame_);
}

void Timeline::Duplicate() {
    if (chosen_.empty()) {
        return;
    }
    Stop();
    int low = kLastFrame, high = 0;
    SelectionBounds(low, high);
    // Find the next vacant interval across the affected tracks. All copies share one offset.
    const int     width = high - low + 1;
    int           start = high + 1;
    std::set<int> tracks;
    for (const auto& id : chosen_) {
        tracks.insert(id.first);
    }
    while (start + width - 1 <= kLastFrame) {
        const int previous = start;
        for (int i : tracks) {
            const auto skip = [&](const auto& keys) {
                const auto end = keys.lower_bound(start + width);
                if (end != keys.begin()) {
                    start = std::max(start, std::prev(end)->first + 1);
                }
            };
            if (Channel() >= 0) {
                skip(Curve(focus_axis_));
            } else {
                skip(Keys(i));
            }
        }
        if (previous == start) {
            break;
        }
    }
    const int step = start - low;
    if (high + step > kLastFrame) {
        return;
    }
    Commit(false, step);
}

void Timeline::ObserveBake(std::function<void(int)> observer) {
    bake_observer_ = std::move(observer);
    if (baking_ >= 0 && bake_observer_) {
        bake_observer_(int(capture_.size()) * 100 / (end_ + 1));
    }
}

void Timeline::ToggleBake() {
    if (baking_ >= 0) {
        return Stop();
    }
    if (!ready_ || selected_.size() != 1 || !selected_.contains(active_) ||
        unsigned(active_) >= objects_.size()) {
        return;
    }
    const auto& obj = std::as_const(objects_)[active_];
    if (obj.locked_ || obj.hidden_ || obj.reference_) {
        return;
    }
    const auto& m = obj.motion_;
    if (!m.enabled_ || m.body_ != 0) {
        return;
    }
    Stop();
    if (m.Baked()) {
        EditMotion edit;
        edit.bakes_[active_] = nullptr;
        if (auto bus = events_.lock()) {
            bus->Publish(edit);
        }
        return;
    }
    if (!simulation_.enabled_) {
        return;
    }
    failed_ = false;
    baking_ = active_;
    capture_.clear();
    NotifyPreview();
    if (bake_observer_) {
        bake_observer_(0);
    }
    SetFrameUpdatesEnabled(true);
}

void Timeline::AdvanceBake() {
    auto bus = events_.lock();
    if (!bus) {
        return Stop();
    }
    const size_t prior = capture_.size();
    BakeSlice    slice{baking_, capture_};
    SeekTimeline request{end_, fps_, false, simulation_, -1, &failed_};
    request.bake_ = &slice;
    bus->Publish(request);
    if (failed_ || capture_.size() <= prior) {
        failed_  = true;
        sampled_ = false;
        return Stop();
    }
    if (capture_.size() < size_t(end_ + 1)) {
        if (bake_observer_) {
            bake_observer_(int(capture_.size()) * 100 / (end_ + 1));
        }
        return;
    }
    EditMotion edit;
    edit.bakes_[baking_] = std::make_shared<const MotionKeys>(std::move(capture_));
    baking_              = -1;
    NotifyPreview();
    bus->Publish(edit);
}
}
