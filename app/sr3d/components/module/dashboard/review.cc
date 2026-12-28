/**
 * @file review.cc
 * @brief Navigate source findings with the same fitted camera motion as ordinary framing.
 */
#include "c.h"
#include "frame-motion.h"

#include <algorithm>
#include <cmath>

namespace XOS::Sr3d::Detail {

/**
 * @brief Temporarily frame a real finding and preserve the original free camera.
 * @param bounds World bounds with neighboring context, absent when leaving review.
 * @param size Current logical canvas dimensions.
 * @param perspective Projection of the mounted viewport.
 * @param animateReturn Ease back only for explicit dismissal.
 */
void CameraController::ReviewSite(
    const std::optional<std::array<std::array<float, 3>, 2>>& bounds,
    SkSize                                                    size,
    bool                                                      perspective,
    bool                                                      animateReturn) {
    if ((!bounds && !review_origin_) || (bounds && size.isEmpty())) {
        return;
    }
    Finish();
    const auto from = camera_.Get();
    if (!review_origin_) {
        review_origin_ = from;
    }
    const auto to =
        bounds
            ? FittedPose(from, *bounds, size.width(), size.height(), fit_, perspective, frame_span_)
            : *review_origin_;
    camera_.SetRecording(!bounds.has_value());
    if (!bounds) {
        review_origin_.reset();
    }
    if (!animate_ || (!bounds && !animateReturn) || from == to) {
        camera_.Replay(to);
        return;
    }

    /*
     * A reading session is temporary. Replaying the sampled pose keeps the gizmo,
     * viewport and orbit panel in sync without publishing a user camera edit.
     */
    turning_ = true;
    surface_.SetAnimationLoop(WindowEvents::Continue(
        [this, from, to, motion = FrameMotion(from, to, fit_, frame_span_)](double elapsed) {
            if (elapsed >= motion.Duration()) {
                camera_.Replay(to);
                Finish();
                return;
            }
            const auto t     = std::clamp(float(elapsed / motion.Duration()), 0.f, 1.f);
            const auto ease  = t * t * (3.f - 2.f * t);
            const auto angle = [ease](float a, float b) {
                return a + std::remainder(b - a, 360.f) * ease;
            };
            auto pose     = motion.At(elapsed);
            pose.heading_ = angle(from.heading_, to.heading_);
            pose.polar_   = angle(from.polar_, to.polar_);
            pose.roll_    = angle(from.roll_, to.roll_);
            camera_.Replay(pose);
        }));
}

}
