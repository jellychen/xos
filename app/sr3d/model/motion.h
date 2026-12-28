/** @file motion.h
 *  @brief Per-object animation in millimeters, radians and local scale.
 */
#ifndef APP_SR3D_MODEL_MOTION_H
#define APP_SR3D_MODEL_MOTION_H

#include "motion-curves.h"

namespace XOS::Sr3d::Detail {
/** @brief Immutable tracks are shared across undo snapshots. Null means no keys. */
struct Motion {
    // Pairs of friction and restitution. A custom pair selects no preset.
    inline static constexpr std::array<std::array<int, 2>, 3> kSurfaces{
        {{50, 0}, {65, 82}, {4, 0}}
    };

    std::shared_ptr<const MotionKeys> keys_;
    bool                              enabled_  = false;
    int                               body_     = 0;    // dynamic, static, kinematic
    int                               shape_    = 0;    // automatic, sphere, box
    int                               mass_     = 100;  // hundredths of a kilogram
    int                               friction_ = 50;
    int                               bounce_   = 0;
    int                               drag_     = 5;
    int                               spin_     = 5;
    Easing                            easing_   = Easing::LINEAR;
    // The captured take shadows the original track until explicitly released.
    std::shared_ptr<const MotionKeys> baked_;

    // Detailed tracks own the keys. keys_ remains their union for the compact timeline.
    std::shared_ptr<const MotionCurves> curves_;

    void SetCurves(std::shared_ptr<const MotionCurves> curves) {
        curves_ = std::move(curves);
        keys_   = curves_ ? curves_->Frames(easing_) : nullptr;
    }

    [[nodiscard]] bool Baked() const {
        return enabled_ && baked_ && !baked_->empty();
    }

    bool operator==(const Motion&) const = default;

    [[nodiscard]] bool Valid() const {
        return easing_ <= Easing::HOLD && unsigned(body_) <= 2 && unsigned(shape_) <= 2 &&
               mass_ >= 1 && mass_ <= 10000 && unsigned(friction_) <= 100 &&
               unsigned(bounce_) <= 100 && unsigned(drag_) <= 100 && unsigned(spin_) <= 100;
    }

    /** Interpolate a rigid take along the shortest arc, including at Euler wraps. */
    static MotionPose BlendRigid(const MotionPose& a, const MotionPose& b, float weight);

    /** @brief Hold the nearest endpoint outside the keyed interval. */
    [[nodiscard]] MotionPose Sample(float frame, const MotionPose& original) const {
        if (curves_ && !Baked()) {
            return curves_->Sample(frame, original, easing_);
        }
        const auto& track = Baked() ? baked_ : keys_;
        if (!track || track->empty()) {
            return original;
        }
        const auto b = track->lower_bound(static_cast<int>(std::ceil(frame)));
        if (b == track->end()) {
            return track->rbegin()->second;
        }
        if (b == track->begin() || b->first == frame) {
            return b->second;
        }
        const auto  a        = std::prev(b);
        const float fraction = (frame - a->first) / (b->first - a->first);
        if (Baked()) {
            return BlendRigid(a->second, b->second, fraction);
        }
        const float t = Ease(easing_, fraction);
        MotionPose  pose;
        for (size_t i = 0; i < pose.size(); ++i) {
            pose[i] = std::lerp(a->second[i], b->second[i], t);
        }
        return pose;
    }
};
}
#endif
