/** @file curves.cc
 *  @brief The graph shares the compact editor's selection and transport. A focused
 *         axis narrows all editing commands to one scalar channel.
 */
#include "v.h"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace XOS::Sr3d::Detail {
float Timeline::OpenHeight() const {
    return Summary() ? kCompact : expanded_;
}

void Timeline::RefreshGraph() {
    if (IsHandle(pressed_)) {
        pressed_ = Target::NONE;
    }
    draft_.reset();
    graph_.reset();
    if (view_ != View::CURVES || unsigned(active_) >= objects_.size()) {
        return;
    }
    const auto& motion = std::as_const(objects_)[active_].motion_;
    if (motion.Baked()) {
        return;
    }
    graph_ = motion.curves_;
    if (!graph_) {
        graph_ = std::make_shared<MotionCurves>(MotionCurves::FromPoses(Keys(active_)));
    }
    if (focus_axis_ >= 0) {
        const auto& line = Curve(focus_axis_);
        std::erase_if(chosen_, [&](const KeyId& id) {
            return id.first != active_ || !line.contains(id.second);
        });
    }
}

// A sparse track may contain only rotation or scale. Open on an actual curve.
// When a specific key is requested, prefer a channel that changes at that frame.
void Timeline::RevealChannel(int frame) {
    if (!graph_) {
        return;
    }
    int best = -1, score = -1, count = 0;
    for (int c = 0; c < 9; ++c) {
        const auto& line = graph_->channels_[c];
        if (line.empty()) {
            continue;
        }
        int rank = c / 3 == property_ ? 1 : 0;
        if (frame >= 0) {
            auto it = line.find(frame);
            if (it == line.end()) {
                continue;
            }
            if ((it != line.begin() && std::prev(it)->second.value_ != it->second.value_) ||
                (std::next(it) != line.end() &&
                 std::next(it)->second.value_ != it->second.value_)) {
                rank += 2;
            }
            if (!graph_->Locked(c) && !graph_->Muted(c)) {
                rank += 4;
            }
        }
        if (rank > score) {
            score = rank;
            best  = c;
        }
        ++count;
    }
    if (best < 0) {
        return;
    }
    property_ = best / 3;
    if (frame >= 0 || count == 1) {
        focus_axis_ = best % 3;
        if (frame >= 0) {
            chosen_ = {
                {active_, frame}
            };
        }
    }
    Range();
}

int Timeline::Channel() const {
    return view_ == View::CURVES && focus_axis_ >= 0 ? property_ * 3 + focus_axis_ : -1;
}

void Timeline::FocusAxis(int j) {
    if (focus_axis_ != j) {
        chosen_.clear();
    }
    focus_axis_ = j;
    draft_.reset();
    editing_ = Target::NONE;
}

bool Timeline::AxisLocked() const {
    return Channel() >= 0 && (!graph_ || !MovableKey(active_) || graph_->Locked(Channel()));
}

bool Timeline::AxisMuted(int axis) const {
    return graph_ && axis >= 0 && graph_->Muted(3 * property_ + axis);
}

const ScalarCurve& Timeline::Curve(int j) const {
    static const ScalarCurve empty;
    if (!graph_ || j < 0) {
        return empty;
    }
    return draft_ && IsHandle(pressed_) && j == focus_axis_ ? *draft_
                                                            : graph_->channels_[3 * property_ + j];
}

int Timeline::PointFrame() const {
    if (Channel() < 0 || chosen_.size() != 1) {
        return -1;
    }
    const auto [i, f] = *chosen_.begin();
    return active_ == i && Curve(focus_axis_).contains(f) ? f : -1;
}

float Timeline::UnitScale() const {
    return property_ == 1 ? 180.f / std::numbers::pi_v<float> : property_ == 2 ? 100.f : 1.f;
}

void Timeline::Range() {
    low_  = 0;
    high_ = 1;
    if (view_ != View::CURVES) {
        return;
    }
    bool first   = true;
    auto include = [&](float v) {
        low_  = first ? v : std::min(low_, v);
        high_ = first ? v : std::max(high_, v);
        first = false;
    };
    for (int j = 0; j < 3; ++j) {
        if (solo_ >= 0 && j != solo_) {
            continue;
        }
        const auto& line = Curve(j);
        for (auto it = line.begin(); it != line.end(); ++it) {
            const auto& k = it->second;
            include(k.value_);
            if (k.mode_ == Easing::BEZIER && std::next(it) != line.end()) {
                const auto& right = std::next(it)->second;
                include(k.value_ + k.right_.offset_);
                include(right.value_ + right.left_.offset_);
            }
        }
    }
    if (high_ - low_ < .001f) {
        low_ -= 1;
        high_ += 1;
    }
}

float Timeline::CurveY(float v) const {
    return kRows + 10 + (high_ - v) / (high_ - low_) * std::max(1.f, LaneBottom() - kRows - 20);
}

Timeline::KeyId Timeline::CurveHit(float x, float y, float radius) const {
    KeyId     hit{-1, -1};
    float     best = radius * radius;
    const int left = Frame(x - radius), right = Frame(x + radius);
    for (int j = 0; j < 3; ++j) {
        if (solo_ >= 0 && j != solo_) {
            continue;
        }
        const auto& line = Curve(j);
        for (auto it = line.lower_bound(left); it != line.end() && it->first <= right; ++it) {
            const float dx = X(it->first) - x, dy = CurveY(it->second.value_) - y;
            const float d = dx * dx + dy * dy;
            if (d < best || (d == best && (hit.first < 0 || j == focus_axis_))) {
                best = d;
                hit  = {j, it->first};
            }
        }
    }
    return hit;
}

int Timeline::CurveAxis(float x, float y) const {
    return CurveHit(x, y, 7).first;
}

void Timeline::ApplyGraph(std::shared_ptr<MotionCurves> graph) {
    if (!graph_ || !graph || *graph_ == *graph || !MovableKey(active_) || !graph->Valid()) {
        return;
    }
    if (auto bus = events_.lock()) {
        Stop();
        EditMotion edit;
        edit.curves_[active_] = std::move(graph);
        bus->Publish(edit);
        Seek(frame_);
    }
}

void Timeline::ToggleAxis(bool lock) {
    if (Channel() < 0 || !graph_ || !MovableKey(active_)) {
        return;
    }
    auto next = std::make_shared<MotionCurves>(*graph_);
    (lock ? next->locked_ : next->muted_) ^= 1u << Channel();
    ApplyGraph(std::move(next));
}

void Timeline::SetValue(float value) {
    const int f = PointFrame();
    if (f < 0 || AxisLocked() || !std::isfinite(value)) {
        return;
    }
    auto next = std::make_shared<MotionCurves>(*graph_);
    value /= UnitScale();
    next->channels_[Channel()].at(f).value_ = property_ == 2 ? std::max(.001f, value) : value;
    ApplyGraph(std::move(next));
}

Easing Timeline::SegmentMode() const {
    const auto& line = Curve(focus_axis_);
    if (line.size() < 2) {
        return TrackEasing();
    }
    auto at = line.lower_bound(chosen_.empty() ? frame_ : chosen_.begin()->second);
    if (at == line.end()) {
        --at;
    }
    if (std::next(at) == line.end() ||
        (chosen_.empty() && at != line.begin() && at->first > frame_)) {
        --at;
    }
    return Segment(line, at, TrackEasing()).mode_;
}

void Timeline::SetInterpolation(Easing mode, bool both) {
    if (Channel() < 0 || AxisLocked()) {
        return;
    }
    auto  next = std::make_shared<MotionCurves>(*graph_);
    auto& line = next->channels_[Channel()];
    if (line.size() < 2) {
        return;
    }
    if (chosen_.empty()) {
        for (auto it = line.begin(); it != line.end(); ++it) {
            SetSegmentMode(line, it, mode);
        }
    } else {
        for (auto [i, f] : chosen_) {
            auto it = line.find(f);
            if (it == line.end()) {
                continue;
            }
            if (it != line.begin() && (both || std::next(it) == line.end())) {
                SetSegmentMode(line, std::prev(it), mode);
            }
            SetSegmentMode(line, it, mode);
        }
    }
    ApplyGraph(std::move(next));
}

std::optional<SkPoint> Timeline::HandlePos(bool incoming) const {
    const int f = PointFrame();
    if (f < 0 || AxisLocked() || IsKeyDrag(pressed_)) {
        return {};
    }
    const auto& line = Curve(focus_axis_);
    auto        at   = line.find(f);
    if (incoming ? at == line.begin() : std::next(at) == line.end()) {
        return {};
    }
    const auto    span   = Segment(line, incoming ? std::prev(at) : at, TrackEasing());
    const auto    handle = incoming ? span.in_ : span.out_;
    const float   x = X(f), y = CurveY(at->second.value_);
    const auto    neighbor = incoming ? std::prev(at) : std::next(at);
    const SkPoint end{
        std::lerp(x, X(neighbor->first), handle.weight_),
        CurveY(at->second.value_ + handle.offset_)};
    // At low zoom a grip should never cover the key itself.
    if (!IsHandle(pressed_) && SkPoint::Distance({x, y}, end) < 9) {
        return {};
    }
    return end;
}

void Timeline::DragHandle(bool incoming, float x, float y, bool shift) {
    const int f = PointFrame();
    if (f < 0 || AxisLocked()) {
        return;
    }
    const auto& source = graph_->channels_[Channel()];
    auto        key    = source.find(f);
    if (incoming ? key == source.begin() : std::next(key) == source.end()) {
        return;
    }
    const auto neighbor = incoming ? std::prev(key) : std::next(key);
    if (SkPoint::Distance(cursor_, down_) < 1.5f) {
        draft_.reset();
        return;
    }
    const auto segment = Segment(source, incoming ? neighbor : key, TrackEasing());
    auto       handle  = incoming ? segment.in_ : segment.out_;
    handle.weight_ =
        std::clamp(handle.weight_ + (x - down_.x()) / (X(neighbor->first) - X(f)), .015f, .985f);
    handle.offset_ += (down_.y() - y) * (high_ - low_) / std::max(1.f, LaneBottom() - kRows - 20);
    // Only three knots can be touched. Restore those before every update so that
    // holding or releasing Shift mid-drag is reversible without copying a whole track.
    if (!draft_) {
        draft_ = source;
    } else {
        auto first = key == source.begin() ? key : std::prev(key);
        for (auto it = first; it != std::next(key); ++it) {
            draft_->at(it->first) = it->second;
        }
        if (std::next(key) != source.end()) {
            draft_->at(std::next(key)->first) = std::next(key)->second;
        }
    }
    if (!MoveHandle(*draft_, f, incoming, handle, TrackEasing(), linked_ != shift)) {
        draft_.reset();
    }
}

void Timeline::CommitHandle() {
    if (!draft_ || AxisLocked() || Channel() < 0) {
        draft_.reset();
        return;
    }
    auto next                  = std::make_shared<MotionCurves>(*graph_);
    next->channels_[Channel()] = std::move(*draft_);
    draft_.reset();
    ApplyGraph(std::move(next));
}
}
