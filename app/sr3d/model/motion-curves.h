/** @file motion-curves.h
 *  @brief Independent position, rotation and scale channels. Time is measured in frames.
 */
#ifndef APP_SR3D_MODEL_MOTION_CURVES_H
#define APP_SR3D_MODEL_MOTION_CURVES_H
#include "simulation.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>

namespace XOS::Sr3d::Detail {
using MotionPose = std::array<float, 9>;
using MotionKeys = std::map<int, MotionPose>;

enum class Easing : uint8_t {
    LINEAR,
    SMOOTH,
    IN,
    OUT,
    HOLD,
    BEZIER,
    INHERIT
};

inline float Ease(Easing easing, float t) {
    switch (easing) {
    case Easing::SMOOTH: return t * t * (3 - 2 * t);
    case Easing::IN:     return t * t * t;
    case Easing::OUT:    return 1 - (1 - t) * (1 - t) * (1 - t);
    case Easing::HOLD:   return 0;
    default:             return t;
    }
}

// Fraction of the neighboring segment's duration, and offset from the owning value.
// Zero weight asks for the monotone tangent. Retiming preserves the curve's shape.
struct CurveHandle {
    float weight_ = 0, offset_ = 0;
    bool  operator==(const CurveHandle&) const = default;
};

struct CurveKnot {
    float       value_ = 0;
    Easing      mode_  = Easing::INHERIT;  // Outgoing segment
    CurveHandle left_, right_;
    bool        operator==(const CurveKnot&) const = default;
};

using ScalarCurve = std::map<int, CurveKnot>;

struct CurveSegment {
    float               first_, last_;
    Easing              mode_;
    CurveHandle         out_, in_;
    [[nodiscard]] float Evaluate(float t) const;
};

// Both the graph painter and the animation sampler use these same control points.
CurveSegment Segment(const ScalarCurve& keys, ScalarCurve::const_iterator from, Easing fallback);
void         SetSegmentMode(ScalarCurve& keys, ScalarCurve::iterator from, Easing mode);
bool         MoveHandle(
            ScalarCurve& keys,
            int          frame,
            bool         incoming,
            CurveHandle  handle,
            Easing       fallback,
            bool         linked);

struct MotionCurves {
    std::array<ScalarCurve, 9> channels_;
    uint16_t                   locked_ = 0, muted_ = 0;
    bool                       operator==(const MotionCurves&) const = default;

    [[nodiscard]] bool Locked(int channel) const {
        return locked_ & (1 << channel);
    }

    [[nodiscard]] bool Muted(int channel) const {
        return muted_ & (1 << channel);
    }

    [[nodiscard]] bool       Valid() const;
    [[nodiscard]] MotionPose Sample(float frame, MotionPose rest, Easing fallback) const;
    [[nodiscard]] std::shared_ptr<const MotionKeys> Frames(Easing fallback) const;
    static MotionCurves                             FromPoses(const MotionKeys& source);
};
}
#endif
