/** @file motion-curves.cc
 *  @brief Weighted time and value interpolation with overshoot-safe automatic tangents.
 */
#include "motion-curves.h"
#include <algorithm>
#include <iterator>

namespace XOS::Sr3d::Detail {
namespace {
using Iter = ScalarCurve::const_iterator;

float Slope(Iter a, Iter b) {
    return (b->second.value_ - a->second.value_) / float(b->first - a->first);
}

float Tangent(const ScalarCurve& keys, Iter at) {
    const auto next = std::next(at);
    if (at == keys.begin()) {
        return Slope(at, next);
    }
    const auto prev = std::prev(at);
    if (next == keys.end()) {
        return Slope(prev, at);
    }
    const float a = Slope(prev, at), b = Slope(at, next);
    if ((a <= 0 && b >= 0) || (a >= 0 && b <= 0)) {
        return 0;
    }
    // Weighted harmonic mean of adjacent secants (monotone cubic Hermite).
    const double left = at->first - prev->first, right = next->first - at->first;
    return float(3 * (left + right) / ((2 * right + left) / a + (right + 2 * left) / b));
}

float Cubic(float a, float b, float c, float d, float t) {
    const float u = 1 - t;
    return u * u * u * a + 3 * u * t * (u * b + t * c) + t * t * t * d;
}

bool ValidHandle(CurveHandle h) {
    return h.weight_ >= 0 && h.weight_ <= 1 && std::isfinite(h.offset_) &&
           (h.weight_ != 0 || h.offset_ == 0);
}
}

CurveSegment Segment(const ScalarCurve& keys, Iter a, Easing fallback) {
    const auto   b = std::next(a);
    const float  y = a->second.value_, z = b->second.value_;
    const auto   mode = a->second.mode_ == Easing::INHERIT ? fallback : a->second.mode_;
    CurveSegment span{
        y, z, mode, {1.f / 3, 0},
           {1.f / 3, 0}
    };
    switch (mode) {
    case Easing::IN:  span.in_.offset_ = y - z; break;
    case Easing::OUT: span.out_.offset_ = z - y; break;
    case Easing::LINEAR:
        span.out_.offset_ = (z - y) / 3;
        span.in_.offset_  = (y - z) / 3;
        break;
    case Easing::BEZIER: {
        const float dt = float(b->first - a->first) / 3;
        if (a->second.right_.weight_ > 0) {
            span.out_ = a->second.right_;
        } else {
            span.out_.offset_ = Tangent(keys, a) * dt;
        }
        if (b->second.left_.weight_ > 0) {
            span.in_ = b->second.left_;
        } else {
            span.in_.offset_ = -Tangent(keys, b) * dt;
        }
        break;
    }
    default: break;
    }
    return span;
}

float CurveSegment::Evaluate(float t) const {
    if (t <= 0) {
        return first_;
    }
    if (t >= 1) {
        return last_;
    }
    if (mode_ != Easing::BEZIER) {
        return std::lerp(first_, last_, Ease(mode_, t));
    }
    float u = t;
    // Invert the x component as well. An arbitrary handle changes time as well as value.
    if (out_.weight_ != 1.f / 3 || in_.weight_ != 1.f / 3) {
        float lo = 0, hi = 1;
        for (int n = 0; n < 22; ++n) {
            const float x = Cubic(0, out_.weight_, 1 - in_.weight_, 1, u);
            if (x == t) {
                break;
            }
            if (x < t) {
                lo = u;
            } else {
                hi = u;
            }
            u = (lo + hi) * .5f;
        }
    }
    return Cubic(first_, first_ + out_.offset_, last_ + in_.offset_, last_, u);
}

void SetSegmentMode(ScalarCurve& keys, ScalarCurve::iterator a, Easing mode) {
    if (a == keys.end() || std::next(a) == keys.end()) {
        return;
    }
    a->second.mode_            = mode;
    a->second.right_           = {};
    std::next(a)->second.left_ = {};
}

bool MoveHandle(
    ScalarCurve& keys,
    int          frame,
    bool         incoming,
    CurveHandle  h,
    Easing       fallback,
    bool         linked) {
    auto p = keys.find(frame);
    if (p == keys.end() || (incoming ? p == keys.begin() : std::next(p) == keys.end()) ||
        !ValidHandle(h) || h.weight_ == 0) {
        return false;
    }
    auto materialize = [&](ScalarCurve::iterator from) {
        auto       to       = std::next(from);
        const auto span     = Segment(keys, from, fallback);
        from->second.mode_  = Easing::BEZIER;
        from->second.right_ = span.out_;
        to->second.left_    = span.in_;
    };
    materialize(incoming ? std::prev(p) : p);
    (incoming ? p->second.left_ : p->second.right_) = h;
    if (linked && p != keys.begin() && std::next(p) != keys.end()) {
        materialize(incoming ? p : std::prev(p));
        auto&       other = incoming ? p->second.right_ : p->second.left_;
        const float left = frame - std::prev(p)->first, right = std::next(p)->first - frame;
        other.offset_ =
            -h.offset_ * (other.weight_ / h.weight_) * (incoming ? right / left : left / right);
        if (!ValidHandle(other)) {
            return false;
        }
    }
    return true;
}

MotionCurves MotionCurves::FromPoses(const MotionKeys& poses) {
    MotionCurves result;
    for (const auto& [frame, pose] : poses) {
        for (int c = 0; c < 9; ++c) {
            auto& line = result.channels_[c];
            line.emplace_hint(line.end(), frame, CurveKnot{pose[c]});
        }
    }
    return result;
}

bool MotionCurves::Valid() const {
    if ((locked_ | muted_) & ~0x1ff) {
        return false;
    }
    for (const auto& keys : channels_) {
        for (const auto& [frame, k] : keys) {
            if (unsigned(frame) > kLastFrame || k.mode_ > Easing::INHERIT ||
                !std::isfinite(k.value_) || !ValidHandle(k.left_) || !ValidHandle(k.right_) ||
                !std::isfinite(k.value_ + k.left_.offset_) ||
                !std::isfinite(k.value_ + k.right_.offset_)) {
                return false;
            }
        }
    }
    return true;
}

MotionPose MotionCurves::Sample(float frame, MotionPose rest, Easing fallback) const {
    for (int i = 0; i < 9; ++i) {
        const auto& line = channels_[i];
        if (line.empty() || Muted(i)) {
            continue;
        }
        auto b = line.lower_bound(int(std::ceil(frame)));
        if (b == line.end()) {
            rest[i] = line.rbegin()->second.value_;
        } else if (b == line.begin() || b->first == frame) {
            rest[i] = b->second.value_;
        } else {
            const auto a = std::prev(b);
            rest[i]      = Segment(line, a, fallback)
                          .Evaluate((frame - a->first) / float(b->first - a->first));
        }
    }
    return rest;
}

std::shared_ptr<const MotionKeys> MotionCurves::Frames(Easing fallback) const {
    auto frames = std::make_shared<MotionKeys>();
    for (const auto& line : channels_) {
        for (const auto& [f, k] : line) {
            frames->try_emplace(f);
        }
    }
    if (frames->empty()) {
        return {};
    }
    for (auto& [frame, pose] : *frames) {
        pose = Sample(frame, {0, 0, 0, 0, 0, 0, 1, 1, 1}, fallback);
    }
    return frames;
}
}
