/** @file rig-sheet.cc
 * @brief Scrub and retime immutable skeletal tracks in the existing document timeline.
 */
#include "rig-sheet.h"
#include "../base/base.h"
#include "components/ui/backend/key-event.h"
#include "components/ui/backend/system-fonts.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkTypeface.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>

namespace XOS::Sr3d::Detail {
using Op = RigOp;

void RigSheet::Sync(std::shared_ptr<const RigView> v) {
    const bool reset = !rig_ || rig_->clip_ != v->clip_ ||
                       (rig_->clips_ != v->clips_ && rig_->clips_ && v->clips_ &&
                        rig_->clips_->size() != v->clips_->size());
    lanes             = ruler + (!v->graph_ && !v->Sequence() ? row : 0);
    const bool filter = reset || rig_->Focused() != v->Focused() ||
                        (v->Focused() && rig_->selected_ != v->selected_);
    if (filter || rig_->tracks_ != v->tracks_ || rig_->end_ != v->end_) {
        rows_.clear();
        for (int i = 0; i < int(v->names_.size()); ++i) {
            if (!v->Focused() || std::ranges::find(v->selected_, i) != v->selected_.end()) {
                rows_.push_back(i);
            }
        }
        if (filter && !reset) {
            std::erase_if(
                chosen_, [&](Id id) { return !std::ranges::binary_search(rows_, id.first); });
            reveal_ = true;
        }
        std::vector<bool> visited(v->end_ + 1);
        summary_.clear();
        if (v->tracks_) {
            for (int i : rows_) {
                for (int time : v->tracks_->at(i)) {
                    if (unsigned(time) < visited.size()) {
                        visited[time] = true;
                    }
                }
            }
        }
        for (int time = 0; time <= v->end_; ++time) {
            if (visited[time]) {
                summary_.push_back(time);
            }
        }
    }
    if (reset) {
        last_strip_ = -1;
        if (rig_ && rig_->Sequence() && v->source_.parent_ == rig_->clip_) {
            saved_left_ = left_;
            saved_span_ = span_;
        }
        Cancel();
        chosen_.clear();
        knot_ = -1;
        left_ = scroll_ = 0;
        span_           = float(v->end_);
    } else if (rig_->tracks_ != v->tracks_) {
        std::erase_if(chosen_, [&](Id id) {
            return unsigned(id.first) >= v->tracks_->size() ||
                   !std::ranges::binary_search((*v->tracks_)[id.first], id.second);
        });
    }
    if (drag_ == Drag::MOVE && chosen_.empty()) {
        Cancel();
    }
    if (!reset && drag_ == Drag::STRIP && unsigned(anchor_) >= v->strips_.size()) {
        Cancel();
    }
    if (reset || rig_->active_ != v->active_ || (v->Sequence() && rig_->strip_ != v->strip_)) {
        reveal_ = true;
        if (!chosen_.empty() &&
            !std::ranges::any_of(chosen_, [&](auto id) { return id.first == v->active_; })) {
            chosen_.clear();
        }
    }
    const bool fit = reset || rig_->active_ != v->active_ || rig_->graph_ != v->graph_ ||
                     rig_->curves_ != v->curves_;
    if (!reset && (rig_->graph_ != v->graph_ || (v->graph_ && rig_->active_ != v->active_))) {
        Cancel();
        chosen_.clear();
        knot_ = -1;
    }
    if (v->pasted_ && (!rig_ || v->pasted_ != rig_->pasted_)) {
        chosen_.clear();
        for (auto key : *v->pasted_) {
            if (std::ranges::binary_search(rows_, key.first)) {
                chosen_.insert(key);
            }
        }
    }
    const bool returning = rig_ && v->Sequence() && rig_->source_.parent_ == v->clip_;
    const bool resized   = rig_ && rig_->end_ != v->end_;
    rig_                 = std::move(v);
    if (fit && rig_->graph_) {
        if (drag_ == Drag::CURVE &&
            (!rig_->curves_ || unsigned(anchor_) >= rig_->curves_->at(channel_).size() ||
             rig_->curves_->at(channel_)[anchor_].frame_ != knot_)) {
            Cancel();
        }
        if (drag_ != Drag::CURVE) {
            FitCurves();
        }
    }
    if (returning && saved_span_ > 0) {
        Window(saved_left_, saved_span_);
    } else if (resized) {
        Window(0, float(rig_->end_));
    }
    if (rig_->playing_ && (rig_->frame_ > left_ + span_ || rig_->frame_ < left_)) {
        Window(rig_->frame_ - (rig_->reverse_ ? .9f : .1f) * span_, span_);
    }
}

float RigSheet::Height(float limit) const {
    if (rig_->graph_) {
        return std::min(limit, 206.f);
    }
    return std::min(
        limit,
        lanes +
            row * std::clamp(
                      float(rig_->Sequence() ? rig_->strips_.size() : rows_.size()), 2.f, 5.f) +
            6);
}

void RigSheet::Window(float left, float span) {
    span_ = std::clamp(span, std::min(6.f, float(rig_->end_)), float(rig_->end_));
    left_ = std::clamp(left, 0.f, rig_->end_ - span_);
}

float RigSheet::X(int f) const {
    return label_ + pad + (f - left_) * std::max(1.f, width_ - label_ - 2 * pad) / span_;
}

int RigSheet::Time(float x) const {
    return std::clamp(
        int(std::round(
            left_ + (x - label_ - pad) * span_ / std::max(1.f, width_ - label_ - 2 * pad))),
        0,
        rig_->end_);
}

int RigSheet::Lane(float y) const {
    return y < lanes ? -1 : int((y - lanes + scroll_) / row);
}

void RigSheet::Send(RigRequest q) {
    if (auto bus = bus_.lock()) {
        bus->Publish(q);
    }
}

void RigSheet::Cancel() {
    drag_    = Drag::NONE;
    delta_   = 0;
    pending_ = -1;
    blocked_ = duplicate_ = false;
    initial_.clear();
    scaling_ = modal_ = false;
    number_.clear();
    factor_        = 1.;
    curve_changed_ = false;
    curve_axis_    = -1;
}

int RigSheet::Destination(int f) const {
    return scaling_ ? pivot_ + int(std::round((f - pivot_) * factor_)) : f + delta_;
}

void RigSheet::FinishMove() {
    if (drag_ == Drag::CURVE) {
        FinishCurve();
        return;
    }
    if (drag_ == Drag::STRIP) {
        FinishStrip();
        return;
    }
    if (!blocked_ && (delta_ || (scaling_ && factor_ != 1))) {
        Edit(
            duplicate_ ? Op::TRACK_DUPLICATE
            : scaling_ ? Op::TRACK_SCALE
                       : Op::TRACK_MOVE,
            delta_,
            scaling_ ? pivot_ : Destination(anchor_));
    }
    Cancel();
}

bool RigSheet::Conflict(int shift, bool copy) const {
    std::set<Id> targets;
    for (auto [i, f] : chosen_) {
        int to = scaling_ ? Destination(f) : f + shift;
        if (scaling_ && !targets.emplace(i, to).second) {
            return true;
        }
        if (to < 0 || to > (copy ? 10000 : rig_->end_) ||
            (std::ranges::binary_search((*rig_->tracks_)[i], to) &&
             (copy || !chosen_.contains({i, to})))) {
            return true;
        }
    }
    return false;
}

void RigSheet::Edit(RigOp op, int shift, int at) {
    RigRequest request{op, shift, double(at)};
    request.pivot_ = pivot_;
    request.scale_ = factor_;
    request.selection_.assign(chosen_.begin(), chosen_.end());
    if (op == Op::TRACK_ERASE) {
        chosen_.clear();
    } else if (op == Op::TRACK_MOVE || op == Op::TRACK_DUPLICATE || op == Op::TRACK_SCALE) {
        chosen_.clear();
        for (auto [i, f] : request.selection_) {
            chosen_.insert({i, Destination(f)});
        }
    }
    Send(std::move(request));
}

bool RigSheet::Selection(RigOp op) {
    if (rig_->graph_ && rig_->curves_ && (op == Op::INSERT || op == Op::ERASE)) {
        bool       insert = op == Op::INSERT;
        int        at     = insert || knot_ < 0 ? rig_->frame_ : knot_;
        RigRequest q{Op::EDIT_CURVE, at, rig_->channels_[channel_]};
        q.pivot_    = at;
        q.axis_     = channel_;
        q.modifier_ = insert ? 2 : 1;
        knot_       = insert ? at : -1;
        Send(q);
        return true;
    }
    if (!rig_->Sequence() && !rig_->graph_ && (op == Op::COPY_KEYS || op == Op::PASTE_KEYS)) {
        RigRequest q{op};
        if (op == Op::COPY_KEYS) {
            q.selection_.assign(chosen_.begin(), chosen_.end());
            if (q.selection_.empty()) {
                for (int i : rig_->selected_) {
                    if (unsigned(i) < rig_->tracks_->size() &&
                        std::ranges::binary_search(rig_->tracks_->at(i), rig_->frame_)) {
                        q.selection_.emplace_back(i, rig_->frame_);
                    }
                }
            }
        }
        Send(std::move(q));
        return true;
    }
    if (chosen_.empty()) {
        return false;
    }
    if (op == Op::ERASE) {
        Edit(Op::TRACK_ERASE, 0, rig_->frame_);
    } else if (op >= Op::LINEAR && op <= Op::EASE) {
        Edit(Op::TRACK_EASING, int(op) - int(Op::LINEAR), rig_->frame_);
    } else {
        return false;
    }
    return true;
}

bool RigSheet::Key(const UI::KeyEvent& key) {
    if (key.pressed_ && (key.control_ || key.super_) && !modal_) {
        auto k = key.symbol_;
        if (k == 'c' || k == 'C' || k == 'v' || k == 'V') {
            if (rig_->Sequence() || rig_->graph_) {
                return true;
            }
            return Selection(k == 'c' || k == 'C' ? Op::COPY_KEYS : Op::PASTE_KEYS);
        }
    }
    if (!key.pressed_ || key.control_ || key.super_) {
        return false;
    }
    const auto ch = key.symbol_;
    const auto k  = ch >= 'A' && ch <= 'Z' ? ch + 32 : ch;
    if (rig_->Sequence() && !modal_) {
        if (ch == 13 || ch == 10 || ch == 0xff0d || ch == 0xff8d) {
            Send({Op::SEQUENCE});
        } else if (k == 'g' || k == 's') {
            Cancel();
            modal_   = true;
            scaling_ = k == 's';
            anchor_  = rig_->strip_;
            strip_   = rig_->strips_[anchor_];
            pivot_   = strip_.start_;
            down_    = cursor_;
            drag_    = Drag::STRIP;
        } else if (k == 'y') {
            Send({Op::STRIP_SOLO});
        } else if (k == 'r') {
            Send({Op::STRIP_REVERSE});
        } else if (k == 'h' || k == 'm') {
            Send({Op::MUTE_STRIP});
        } else if (k == 'x' || ch == 127 || ch == 8 || ch == 0xffff) {
            Send({Op::REMOVE_STRIP});
        } else if (k == 'd' && key.shift_) {
            Send({Op::COPY_STRIP});
        } else if (ch == 27 || ch == 0xff1b) {
            Cancel();
        } else if (ch == 0xff50 || ch == 0xf729) {
            Window(0, float(rig_->end_));
        } else {
            return false;
        }
        return true;
    }
    if (modal_) {
        if (ch == 27 || ch == 0xff1b) {
            Cancel();
        } else if (ch == 13 || ch == 10 || ch == 0xff0d || ch == 0xff8d) {
            FinishMove();
        } else {
            if (drag_ == Drag::CURVE && (k == 'x' || k == 'y')) {
                curve_axis_ = curve_axis_ == int(k - 'x') ? -1 : int(k - 'x');
            } else if ((ch == 8 || ch == 0xff08 || ch == 127) && !number_.empty()) {
                number_.pop_back();
            } else if (ch == '-') {
                if (number_.starts_with('-')) {
                    number_.erase(0, 1);
                } else {
                    number_.insert(0, 1, '-');
                }
            } else if (
                number_.size() < 8 &&
                ((ch >= '0' && ch <= '9') || (ch == '.' && (scaling_ || drag_ == Drag::CURVE) &&
                                              number_.find('.') == std::string::npos))) {
                number_ += char(ch);
            }
            if (drag_ == Drag::CURVE) {
                MoveCurve(key.shift_);
                return true;
            }
            double n = std::clamp(std::strtod(number_.c_str(), nullptr), -10000., 10000.);
            if (scaling_) {
                factor_ = number_.empty() ? 1 : n;
            } else {
                delta_ = int(n);
            }
            if (drag_ == Drag::STRIP) {
                MoveStrip();
            } else {
                blocked_ = Conflict(delta_, duplicate_);
            }
        }
        return true;
    }
    if (rig_->graph_ && rig_->curves_) {
        if (ch == 27 || ch == 0xff1b) {
            Cancel();
            knot_ = -1;
            return true;
        }
        if (k == 'f' || ch == 0xff50 || ch == 0xf729) {
            FitCurves();
            Window(0, float(rig_->end_));
            return true;
        }
        if (k == 'i' || k == 'x' || ch == 127 || ch == 8 || ch == 0xffff) {
            return Selection(k == 'i' ? Op::INSERT : Op::ERASE);
        }
        if (k == 'g' || (k == 'd' && key.shift_)) {
            auto& curve = rig_->curves_->at(channel_);
            auto  at    = std::ranges::find(curve, knot_, &RigKnot::frame_);
            if (at == curve.end()) {
                return true;
            }
            Cancel();
            modal_     = true;
            drag_      = Drag::CURVE;
            down_      = cursor_;
            anchor_    = int(at - curve.begin());
            handle_    = 0;
            preview_   = *at;
            duplicate_ = k == 'd';
            blocked_   = duplicate_;
            return true;
        }
        return k == 's' || k == 'a' || k == 'r' || k == 'd';
    }
    if (k == 'g' || k == 's' || (k == 'd' && key.shift_)) {
        if (chosen_.empty()) {
            return true;
        }
        Cancel();
        modal_     = true;
        scaling_   = k == 's';
        duplicate_ = k == 'd';
        pivot_     = rig_->frame_;
        anchor_    = chosen_.begin()->second;
        down_      = cursor_;
        drag_      = Drag::MOVE;
        blocked_   = duplicate_;
        return true;
    }
    if (k == 'x') {
        Selection(Op::ERASE);
        return true;
    }
    if (ch == 27 || ch == 0xff1b) {
        if (drag_ == Drag::NONE && chosen_.empty()) {
            return false;
        }
        if (drag_ == Drag::BOX) {
            chosen_ = initial_;
        } else if (drag_ == Drag::NONE) {
            chosen_.clear();
        }
        Cancel();
    } else if (ch == 127 || ch == 8 || ch == 0xffff || ch == 0xff08) {
        return Selection(Op::ERASE);
    } else if (ch == 'a' || ch == 'A') {
        chosen_.clear();
        for (int i : rows_) {
            for (int f : (*rig_->tracks_)[i]) {
                if (f <= rig_->end_) {
                    chosen_.insert({i, f});
                }
            }
        }
    } else if (ch == 'f' || ch == 'F' || ch == 0xff50 || ch == 0xf729) {
        if (chosen_.empty() || (ch != 'f' && ch != 'F')) {
            Window(0, float(rig_->end_));
        } else {
            int lo = rig_->end_, hi = 0;
            for (auto [i, f] : chosen_) {
                lo = std::min(lo, f);
                hi = std::max(hi, f);
            }
            float range = std::max(8.f, 1.25f * (hi - lo));
            Window((lo + hi - range) * .5f, range);
        }
    } else if (ch == 'p' || ch == 'P') {
        if (key.alt_ || chosen_.empty()) {
            Send({Op::CLEAR_RANGE});
        } else {
            int lo = rig_->end_, hi = 0;
            for (auto [i, f] : chosen_) {
                lo = std::min(lo, f);
                hi = std::max(hi, f);
            }
            if (hi > lo) {
                Send({Op::PREVIEW_RANGE, lo, double(hi)});
            }
        }
    } else {
        return false;
    }
    return true;
}

void RigSheet::Pointer(const UI::PointerEvent& e) {
    using Type    = UI::PointerEvent::Type;
    using Button  = UI::PointerEvent::Button;
    const float x = e.x_, y = e.y_, w = std::max(1.f, width_ - label_ - 2 * pad);
    const int   at = Time(x), laneId = Lane(y);
    const int i = rig_->Sequence() ? laneId : unsigned(laneId) < rows_.size() ? rows_[laneId] : -1;
    cursor_     = {x, y};
    if (e.type_ == Type::CANCEL || (e.type_ == Type::DOWN && e.button_ == Button::SECONDARY)) {
        if (drag_ == Drag::BOX) {
            chosen_ = initial_;
        }
        Cancel();
        return;
    }
    if (modal_) {
        if (e.type_ == Type::DOWN && e.button_ == Button::PRIMARY) {
            FinishMove();
        } else if (e.type_ == Type::MOVE && number_.empty()) {
            if (drag_ == Drag::CURVE) {
                MoveCurve(e.extend_selection_);
                return;
            }
            if (scaling_) {
                const auto base = down_.x() - X(pivot_);
                factor_         = std::clamp(
                    1. + (x - down_.x()) / (std::abs(base) < 20 ? 80. : base), -100., 100.);
            } else {
                delta_ = int(std::round((x - down_.x()) * span_ / w));
            }
            if (drag_ == Drag::STRIP) {
                MoveStrip();
            } else {
                blocked_ = Conflict(delta_, duplicate_);
            }
        }
        return;
    }
    if (rig_->Sequence() && StripPointer(e)) {
        return;
    }
    if (rig_->graph_ && rig_->curves_ && CurvePointer(e)) {
        return;
    }
    if (e.type_ == Type::SCROLL) {
        float       dy    = e.ResolveScrollDistance(e.scroll_y_, height_ - lanes);
        float       dx    = e.ResolveScrollDistance(e.scroll_x_, w);
        const float limit = std::max(
            0.f,
            lanes + row * (rig_->Sequence() ? rig_->strips_.size() : rows_.size()) - height_ + 5);
        if (std::abs(dx) > std::abs(dy)) {
            Window(left_ + dx * span_ / w, span_);
        } else if (
            !rig_->graph_ && y >= lanes && limit > 0 && !e.control_ && !e.extend_selection_) {
            scroll_ = std::clamp(scroll_ + dy, 0.f, limit);
        } else {
            float k    = std::clamp((x - label_ - pad) / w, 0.f, 1.f);
            float span = std::clamp(
                span_ * std::exp(dy * .009f), std::min(6.f, float(rig_->end_)), float(rig_->end_));
            Window(left_ + (span_ - span) * k, span);
        }
        return;
    }
    if (e.type_ == Type::DOWN) {
        Cancel();
        down_   = cursor_;
        origin_ = left_;
        anchor_ = at;
        if (e.button_ == Button::MIDDLE) {
            drag_ = Drag::PAN;
            return;
        }
        if (e.button_ != Button::PRIMARY || y < header) {
            return;
        }
        if (y >= ruler && y < lanes) {
            if (x < label_) {
                chosen_.clear();
                for (int n : rows_) {
                    for (int f : rig_->tracks_->at(n)) {
                        if (f <= rig_->end_) {
                            chosen_.insert({n, f});
                        }
                    }
                }
                return;
            }
            auto  it   = std::ranges::lower_bound(summary_, at);
            float best = 7;
            int   snap = -1;
            for (int k = int(it - summary_.begin()) - 1; k <= int(it - summary_.begin()); ++k) {
                if (unsigned(k) >= summary_.size()) {
                    continue;
                }
                float d = std::abs(X(summary_[k]) - x);
                if (d < best) {
                    best = d;
                    snap = summary_[k];
                }
            }
            if (snap >= 0) {
                std::vector<Id> column;
                for (int n : rows_) {
                    if (std::ranges::binary_search(rig_->tracks_->at(n), snap)) {
                        column.emplace_back(n, snap);
                    }
                }
                bool selected =
                    std::ranges::all_of(column, [&](Id id) { return chosen_.contains(id); });
                if (e.extend_selection_ && selected) {
                    for (auto id : column) {
                        chosen_.erase(id);
                    }
                    return;
                }
                if (!e.extend_selection_ && !selected) {
                    chosen_.clear();
                }
                chosen_.insert(column.begin(), column.end());
                anchor_    = snap;
                duplicate_ = e.control_ || e.toggle_selection_;
                drag_      = Drag::MOVE;
                Send({Op::SEEK, snap});
                return;
            }
        }
        if (x < label_) {
            chosen_.clear();
            if (unsigned(i) < rig_->tracks_->size()) {
                if (e.extend_selection_) {
                    RigRequest q{Op::SELECT_GROUP};
                    q.modifier_ = 2;
                    q.selection_.emplace_back(i, 0);
                    Send(q);
                } else {
                    Send({Op::SELECT, i});
                }
            } else if (y < lanes) {
                Window(0, float(rig_->end_));
            }
            return;
        }
        if (y < ruler && e.extend_selection_) {
            drag_ = Drag::RANGE;
            return;
        }
        if (y >= lanes && unsigned(i) < rig_->tracks_->size()) {
            auto& lane    = (*rig_->tracks_)[i];
            auto  it      = std::lower_bound(lane.begin(), lane.end(), at);
            int   nearest = -1;
            for (int k = int(it - lane.begin()) - 1; k <= int(it - lane.begin()); ++k) {
                if (unsigned(k) < lane.size() && lane[k] <= rig_->end_ &&
                    std::abs(X(lane[k]) - x) < 7 &&
                    (nearest < 0 || std::abs(X(lane[k]) - x) < std::abs(X(nearest) - x))) {
                    nearest = lane[k];
                }
            }
            if (nearest >= 0) {
                Id id{i, nearest};
                if (e.extend_selection_ && chosen_.erase(id)) {
                    return;
                }
                if (!e.extend_selection_ && !chosen_.contains(id)) {
                    chosen_.clear();
                }
                chosen_.insert(id);
                anchor_    = nearest;
                duplicate_ = e.control_ || e.toggle_selection_;
                drag_      = Drag::MOVE;
                Send({Op::TRACK_SEEK, i, double(anchor_)});
                return;
            }
        }
        if (!e.extend_selection_) {
            chosen_.clear();
        }
        if (y >= lanes) {
            initial_ = chosen_;
            drag_    = Drag::BOX;
            return;
        }
        drag_ = Drag::SEEK;
    }
    if (drag_ == Drag::NONE) {
        return;
    }
    const bool finish = e.type_ == Type::UP;
    switch (drag_) {
    case Drag::PAN: Window(origin_ + (down_.x() - x) * span_ / w, span_); break;
    case Drag::RANGE:
        if (finish) {
            if (at == anchor_) {
                Send({Op::CLEAR_RANGE});
            } else {
                Send({Op::PREVIEW_RANGE, std::min(anchor_, at), double(std::max(anchor_, at))});
            }
        }
        break;
    case Drag::SEEK:
        if (finish || pending_ != at) {
            pending_ = at;
            Send({Op::SEEK, at, finish ? 0. : -1.});
        }
        break;
    case Drag::MOVE:
        delta_   = int(std::round((x - down_.x()) * span_ / w));
        blocked_ = Conflict(delta_, duplicate_);
        if (finish && delta_ && !blocked_) {
            Edit(duplicate_ ? Op::TRACK_DUPLICATE : Op::TRACK_MOVE, delta_, anchor_ + delta_);
        }
        break;
    case Drag::BOX: {
        const bool box = SkPoint::Distance(down_, cursor_) > 3;
        chosen_        = initial_;
        if (box) {
            auto rect = SkRect::MakeLTRB(down_.x(), down_.y(), x, y).makeSorted();
            for (int n = std::max(0, Lane(rect.top()));
                 n <= Lane(rect.bottom()) && n < int(rows_.size());
                 ++n) {
                for (int f : (*rig_->tracks_)[rows_[n]]) {
                    if (rect.contains(X(f), lanes + (n + .5f) * row - scroll_)) {
                        chosen_.insert({rows_[n], f});
                    }
                }
            }
        } else if (finish) {
            Send({Op::TRACK_SEEK, i, double(at)});
        }
        break;
    }
    default: break;
    }
    if (finish) {
        Cancel();
    }
}

bool RigSheet::StripPointer(const UI::PointerEvent& e) {
    using Type = UI::PointerEvent::Type;
    if (e.type_ == Type::DOWN && e.y_ >= lanes && e.button_ == UI::PointerEvent::Button::PRIMARY) {
        int i = Lane(e.y_);
        if (unsigned(i) >= rig_->strips_.size()) {
            return true;
        }
        Cancel();
        down_   = cursor_;
        strip_  = rig_->strips_[i];
        anchor_ = i;
        float l = X(strip_.start_), r = X(strip_.End());
        if (e.x_ >= label_ && (e.x_ < l || e.x_ > r)) {
            drag_ = Drag::SEEK;
            Send({Op::SEEK, Time(e.x_)});
        } else {
            if (e.x_ >= label_) {
                const auto now = std::chrono::steady_clock::now();
                if (last_strip_ == i && now - last_click_ < std::chrono::milliseconds(420) &&
                    SkPoint::Distance(last_point_, down_) <= 5) {
                    last_strip_ = -1;
                    RigRequest q{Op::OPEN_SOURCE, i};
                    q.pivot_ = Time(e.x_);
                    Send(q);
                    return true;
                }
                last_point_ = down_;
                last_click_ = now;
                last_strip_ = i;
                drag_       = Drag::STRIP;
                handle_     = e.x_ < l + 6 ? -1 : e.x_ > r - 6 ? 1 : 0;
            }
            Send({Op::PICK_STRIP, i});
        }
        return true;
    }
    if (drag_ != Drag::STRIP) {
        return false;
    }
    if (unsigned(anchor_) >= rig_->strips_.size()) {
        Cancel();
        return true;
    }
    const auto& original = rig_->strips_[anchor_];
    int         offset =
        int(std::round((e.x_ - down_.x()) * span_ / std::max(1.f, width_ - label_ - 2 * pad)));
    if (handle_ == -1) {
        strip_.start_  = std::clamp(original.start_ + offset, 0, original.End() - 1);
        strip_.length_ = original.End() - strip_.start_;
    } else if (handle_ == 1) {
        strip_.length_ = std::clamp(original.length_ + offset, 1, 10000 - strip_.start_);
    } else {
        strip_.start_ = std::clamp(original.start_ + offset, 0, 10000 - strip_.length_);
    }
    if (e.type_ == Type::UP) {
        FinishStrip();
    }
    return true;
}

void RigSheet::MoveStrip() {
    const auto& original = rig_->strips_[anchor_];
    if (scaling_) {
        strip_.length_ = int(std::round(original.length_ * factor_));
    } else {
        strip_.start_ = original.start_ + delta_;
    }
    blocked_       = strip_.start_ < 0 || strip_.length_ < 1 || strip_.End() > 10000;
    strip_.start_  = std::clamp(strip_.start_, 0, 9999);
    strip_.length_ = std::clamp(strip_.length_, 1, 10000 - strip_.start_);
}

void RigSheet::FinishStrip() {
    const auto& original = rig_->strips_[anchor_];
    if (!blocked_ && (strip_.start_ != original.start_ || strip_.length_ != original.length_)) {
        last_strip_ = -1;
        RigRequest q{Op::EDIT_STRIP, anchor_, double(strip_.length_)};
        q.pivot_ = strip_.start_;
        Send(q);
    }
    Cancel();
}

void RigSheet::Draw(SkCanvas& c, SkRect area) {
    width_  = area.width();
    height_ = area.height();
    label_  = std::clamp(width_ * .155f, 90.f, 164.f);
    if (width_ < label_ + 42 || height_ < lanes) {
        return;
    }
    const auto& v = *rig_;
    if (reveal_) {
        const int   active = int(std::ranges::lower_bound(rows_, v.active_) - rows_.begin());
        const float top    = (v.Sequence() ? v.strip_ : active) * row;
        scroll_ = std::clamp(scroll_, std::max(0.f, top + row + lanes - height_ + 4), top);
        reveal_ = false;
    }
    scroll_ = std::clamp(
        scroll_,
        0.f,
        std::max(
            0.f, lanes + row * (v.Sequence() ? v.strips_.size() : rows_.size()) - height_ + 5));
    const bool    light = CurrentPalette().light_;
    const SkColor text = light ? 0xff4d5665 : 0xffbdc3cf, accent = light ? 0xff196ed4 : 0xff62adff,
                  edge = light ? 0x1a000000 : 0x16ffffff, sel = light ? 0x201978df : 0x364282cb;
    static const SkFont font(
        UI::GetSystemFontManager()->matchFamilyStyleCharacter(
            nullptr, SkFontStyle(), nullptr, 0, '0'),
        11);
    static const SkFont localized(
        UI::GetSystemFontManager()->matchFamilyStyleCharacter(
            nullptr, SkFontStyle(), nullptr, 0, 0x9aa8),
        11);
    SkPaint pen;
    pen.setAntiAlias(true);
    auto rect = [&](float x, float y, float w, float h, SkColor color, float radius = 0) {
        pen.setColor(color);
        c.drawRoundRect(SkRect::MakeXYWH(x, y, w, h), radius, radius, pen);
    };
    auto label =
        [&](const std::string& value, float x, float y, SkColor color, bool local = false) {
            pen.setColor(color);
            c.drawString(value.c_str(), x, y, local ? localized : font, pen);
        };
    auto diamond = [&](float x, float y, float radius, SkColor color) {
        c.save();
        c.translate(x, y);
        c.rotate(45);
        rect(-radius, -radius, 2 * radius, 2 * radius, color, 1);
        c.restore();
    };
    const int at = drag_ == Drag::MOVE ? Destination(anchor_) : pending_ >= 0 ? pending_ : v.frame_;
    rect(0, header, width_, ruler, light ? 0x0e000000 : 0x30000000);
    rect(label_ - 1, header, 1, height_ - header, edge);
    if (modal_) {
        char value[64];
        if (drag_ == Drag::CURVE) {
            std::snprintf(
                value,
                sizeof(value),
                "%s %s  %d   %.4g",
                duplicate_ ? "D" : "G",
                curve_axis_ == 0   ? "X"
                : curve_axis_ == 1 ? "Y"
                                   : "",
                preview_.frame_,
                preview_.value_);
        } else if (scaling_) {
            std::snprintf(value, sizeof(value), "S   %.3f x", factor_);
        } else {
            std::snprintf(value, sizeof(value), "%s   %+d", duplicate_ ? "Shift+D" : "G", delta_);
        }
        label(value, 10, 16, blocked_ ? 0xfff67281 : accent);
    } else {
        label(
            Translate(
                v.Sequence() ? "@rigSequence"
                : v.graph_   ? "@timeCurves"
                             : "@rigTree"),
            12,
            16,
            text,
            true);
    }
    c.save();
    c.clipRect(SkRect::MakeLTRB(label_, header, width_, height_));
    if (v.preview_end_ >= 0 || drag_ == Drag::RANGE) {
        int a = v.preview_start_, b = v.preview_end_;
        if (drag_ == Drag::RANGE) {
            a = std::min(anchor_, Time(cursor_.x()));
            b = std::max(anchor_, Time(cursor_.x()));
        }
        rect(label_, header, std::max(0.f, X(a) - label_), height_, 0x49000000);
        rect(X(b), header, std::max(0.f, width_ - X(b)), height_, 0x49000000);
        rect(X(a), header, X(b) - X(a), 2, accent);
    }
    int step = 1;
    for (int s : {1, 2, 5, 10, 20, 30, 60, 120, 240, 500, 1000, 2000, 5000, 10000}) {
        step = s;
        if (X(step) - X(0) > 48) {
            break;
        }
    }
    for (int f = int(left_ / step) * step; f <= std::min(float(v.end_), left_ + span_ + 1);
         f += step) {
        float x = X(f);
        if (std::abs(x - X(at)) > 24) {
            label(std::to_string(f), x - 3 * std::to_string(f).size(), header + 16, text);
        }
        rect(x, ruler - 4, 1, height_ - ruler + 4, edge);
        if (step % 5 == 0) {
            for (int j = 1; j < 5 && f + j * step / 5 <= v.end_; ++j) {
                rect(X(f + j * step / 5), ruler - 4, 1, 4, text);
            }
        }
    }
    c.restore();
    c.save();
    if (lanes > ruler) {
        rect(0, ruler, width_, row, light ? 0x0c33598a : 0x143b98fe);
        rect(0, lanes - 1, width_, 1, edge);
        diamond(15, ruler + row * .5f, 3.7f, accent);
        label(
            Translate(v.Focused() ? "@rigSelection" : "@rigSummary"),
            26,
            ruler + row * .5f + 4,
            text,
            true);
        c.save();
        c.clipRect(SkRect::MakeLTRB(label_, ruler, width_, height_));
        if (v.ghosts_ && !v.hidden_) {
            for (auto f : {v.prev_pose_, v.next_pose_}) {
                if (f >= 0) {
                    rect(
                        X(f) - 1,
                        ruler,
                        2,
                        height_ - ruler,
                        f < v.frame_ ? 0x6530bae8 : 0x65fd9475);
                }
            }
        }
        std::set<int> selected;
        for (auto [i, f] : chosen_) {
            selected.insert(f);
        }
        auto start = std::ranges::lower_bound(summary_, int(left_) - 1);
        for (auto it = start; it != summary_.end() && *it <= left_ + span_ + 1; ++it) {
            bool picked = selected.contains(*it);
            diamond(
                X(*it),
                ruler + row * .5f,
                picked ? 4.9f : 3.9f,
                picked  ? accent
                : light ? 0xff48679f
                        : 0xffa9c6eb);
        }
        if (drag_ == Drag::MOVE && (delta_ || scaling_)) {
            for (int f : selected) {
                diamond(X(Destination(f)), ruler + row * .5f, 4.9f, blocked_ ? 0xffee6976 : accent);
            }
        }
        c.restore();
    }
    c.clipRect(SkRect::MakeLTRB(0, lanes, width_, height_));
    if (v.Sequence()) {
        const auto& strips = v.strips_;
        for (int i = int(scroll_ / row); i < int(strips.size()); ++i) {
            const float top = lanes + i * row - scroll_;
            if (top > height_) {
                break;
            }
            const bool  active = i == v.strip_;
            const auto& strip  = drag_ == Drag::STRIP && anchor_ == i ? strip_ : strips[i];
            const auto& name   = (*v.clips_)[strip.source_];
            if (active) {
                rect(0, top, width_, row, sel);
            }
            c.save();
            c.clipRect(SkRect::MakeXYWH(0, top, label_ - 5, row));
            const bool dim = strip.muted_ || (v.solo_ >= 0 && i != v.solo_);
            label(
                strip.solo_       ? "S"
                : strip.additive_ ? "+"
                                  : std::to_string(i + 1),
                8,
                top + 16,
                strip.solo_ ? 0xff2ed5bc : accent);
            label(name, 32, top + 16, dim ? 0xff85898f : text, true);
            c.restore();
            float l = X(strip.start_), r = X(strip.End());
            c.save();
            c.clipRect(SkRect::MakeLTRB(label_, top, width_, top + row));
            SkColor color = dim               ? 0xff555964
                            : strip.additive_ ? (active ? 0xff0e887e : 0xff376a68)
                            : active          ? 0xff2e71cb
                                              : 0xff476080;
            if (blocked_ && active) {
                color = 0xffab4254;
            }
            rect(l, top + 2, r - l, row - 4, color, 4);
            c.clipRect(SkRect::MakeLTRB(l, top, r, top + row));
            int prior = -1;
            if (strip.auto_blend_ && !strip.additive_ && v.solo_ < 0) {
                for (int j = 0; j < int(strips.size()); ++j) {
                    auto& a = drag_ == Drag::STRIP && anchor_ == j ? strip_ : strips[j];
                    if (j == i || a.muted_ || a.additive_ || !a.influence_ ||
                        a.start_ > strip.start_ || (a.start_ == strip.start_ && j > i)) {
                        continue;
                    }
                    prior = std::max(prior, a.End());
                }
            }
            if (!dim && r - l > 8) {
                const auto y = [&](double f) {
                    return top + row - 3 - float(strip.Weight(f, prior)) * (row - 6);
                };
                float x1 = std::max(label_, l), x2 = std::min(width_, r);
                auto at = [&](float x) { return strip.start_ + (x - l) * strip.length_ / (r - l); };
                if (x2 > x1) {
                    float lastY = y(at(x1));
                    int   steps = std::clamp(int(x2 - x1), 1, 90);
                    for (int j = 1; j <= steps; ++j) {
                        float x    = x1 + (x2 - x1) * j / steps;
                        float yy   = y(at(x));
                        auto  prev = x1 + (x2 - x1) * (j - 1) / steps;
                        pen.setColor(0x82bce6ff);
                        c.drawLine(prev, lastY, x, yy, pen);
                        if (yy > top + 4) {
                            rect(prev, top + 2, x - prev, yy - top - 2, 0x38101e34, 0);
                        }
                        lastY = yy;
                    }
                }
                if ((r - l) / strip.repeat_ > 4) {
                    for (int n = 1; n < strip.repeat_; ++n) {
                        rect(l + (r - l) * n / strip.repeat_, top + 4, 1, row - 8, 0x63ffffff, 0);
                    }
                }
            }
            if (r - l > 30) {
                rect(l + 3, top + 7, 2, row - 14, 0x98ffffff, 1);
                rect(r - 5, top + 7, 2, row - 14, 0x98ffffff, 1);
                label(
                    (strip.reverse_ ? "◀  " : "") + name + "    " + std::to_string(strip.start_) +
                        " – " + std::to_string(strip.End()) +
                        (strip.repeat_ > 1 ? "   ×" + std::to_string(strip.repeat_) : "") +
                        (strip.influence_ != 100 ? "   " + std::to_string(strip.influence_) + "%"
                                                 : ""),
                    l + 12,
                    top + 16,
                    0xffffffff,
                    true);
            }
            c.restore();
        }
    } else if (v.graph_ && v.curves_) {
        DrawCurves(c);
    } else {
        for (int n = int(scroll_ / row); n < int(rows_.size()); ++n) {
            const int   i = rows_[n];
            const float y = lanes + n * row - scroll_;
            if (y > height_) {
                break;
            }
            const bool active = i == v.active_;
            if (active) {
                rect(0, y, width_, row, sel);
            } else if (v.bones_[i].selected_) {
                rect(0, y, label_, row, sel);
            } else if (n % 2) {
                rect(0, y, width_, row, light ? 0x06000000 : 0x07ffffff);
            }
            if (active) {
                rect(0, y, 3, row, accent);
            }
            const float mid = y + row * .5f;
            c.save();
            const bool showDrive = active && v.ik_enabled_;
            c.clipRect(SkRect::MakeLTRB(0, y, label_ - (showDrive ? 33 : 5), y + row));
            const float inset   = v.bones_[i].parent_ >= 0 ? 12 : 0;
            const bool  changed = std::ranges::find(v.modified_, i) != v.modified_.end();
            diamond(
                15 + inset,
                mid,
                changed ? 4.f : 2.7f,
                changed  ? (light ? 0xffac6507 : 0xffffc363)
                : active ? accent
                         : text);
            label(v.names_[i], 26 + inset, mid + 4, active ? accent : text, true);
            c.restore();
            const auto driveColor = [&](bool ik) {
                return ik ? (light ? 0xff196ed4 : 0xff86c3ff) : (light ? 0xff06785c : 0xff71dcba);
            };
            if (showDrive) {
                const bool ik = v.HasIK();
                rect(label_ - 31, y + 3, 25, row - 6, ik ? 0x25448eff : 0x2546ca9f, 4);
                label(ik ? "IK" : "FK", label_ - 25, mid + 4, driveColor(ik));
            }
            c.save();
            c.clipRect(SkRect::MakeLTRB(label_, y, width_, y + row));
            if (showDrive && v.drive_.size() > 1) {
                for (size_t k = 0; k < v.drive_.size(); ++k) {
                    const auto [f, ik] = v.drive_[k];
                    const int   end    = k + 1 < v.drive_.size() ? v.drive_[k + 1].first : v.end_;
                    const float x = std::max(label_, X(f)), next = std::min(width_, X(end));
                    if (next > x) {
                        rect(x, y + row - 3, next - x, 2, driveColor(ik), 1);
                    }
                }
            }
            const auto& times = (*v.tracks_)[i];
            auto        first = std::lower_bound(times.begin(), times.end(), int(left_) - 1);
            auto        last =
                std::upper_bound(first, times.end(), std::min(v.end_, int(left_ + span_) + 1));
            for (auto it = first; it != last; ++it) {
                bool selected = chosen_.contains({i, *it});
                if (selected && drag_ == Drag::MOVE && (delta_ || scaling_) && !duplicate_) {
                    continue;
                }
                diamond(
                    X(*it),
                    mid,
                    selected ? 4.4f : 3.6f,
                    selected ? accent
                    : active ? (light ? 0xff26384f : 0xfff4f7ff)
                             : text);
            }
            if (drag_ == Drag::MOVE && (delta_ || scaling_)) {
                for (auto it = chosen_.lower_bound({i, 0}); it != chosen_.end() && it->first == i;
                     ++it) {
                    diamond(X(Destination(it->second)), mid, 4.4f, blocked_ ? 0xffee6976 : accent);
                }
            }
            c.restore();
        }
    }
    if (drag_ == Drag::BOX) {
        auto r = SkRect::MakeLTRB(down_.x(), down_.y(), cursor_.x(), cursor_.y()).makeSorted();
        rect(r.left(), r.top(), r.width(), r.height(), sel);
        pen.setStyle(SkPaint::kStroke_Style);
        pen.setColor(accent);
        c.drawRect(r, pen);
        pen.setStyle(SkPaint::kFill_Style);
    }
    c.restore();
    const float x = X(at);
    if (x >= label_ && x < width_) {
        const auto  value  = std::to_string(at);
        float       w      = std::max(27.f, 7.f * value.size() + 9);
        const float center = std::clamp(x, label_ + w * .5f, width_ - w * .5f);
        rect(x - .75f, ruler - 3, 1.5f, height_ - ruler + 3, accent);
        rect(center - w * .5f, header + 2, w, ruler - 4, blocked_ ? 0xffc84554 : 0xff296fcd, 5);
        label(value, center - 3 * value.size(), header + 16, 0xffffffff);
    }
    if (!v.graph_ && row * (v.Sequence() ? v.strips_.size() : rows_.size()) > height_ - lanes) {
        const float k =
            (height_ - lanes) / (row * (v.Sequence() ? v.strips_.size() : rows_.size()));
        rect(width_ - 5, lanes + k * scroll_, 3, (height_ - lanes) * k, 0x80a9abaf, 1.5f);
    }
}
}
