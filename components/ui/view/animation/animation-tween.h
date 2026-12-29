/**
 * @file animation-tween.h
 * @brief Prepares typed property interpolation used by direct animation and timelines.
 */

#ifndef NXR_UI_VIEW_ANIMATION_TWEEN_H
#define NXR_UI_VIEW_ANIMATION_TWEEN_H

#include "affine-interpolation.h"
#include "animation-options.h"
#include "animation-pose.h"
#include "animation-values.h"

#include <memory>
#include <utility>

namespace XOS::UI {

class Element;

namespace Detail {

class AnimationKeyframeTween;

/**
 * @brief Interpolates only the explicitly supplied destinations.
 */
class AnimationTween final {
public:

    /**
     * @brief Prepare a tween from validated endpoints and the current pose.
     * @param current Current values for every animated property.
     * @param values Explicit endpoints, with absent endpoints drawn from the current pose.
     * @param easing Inherited curve for animations that specify keyframes.
     * @param rotation Rotation applied to the content.
     */
    AnimationTween(
        const AnimationPose&   current,
        const AnimationValues& values,
        const Easing&          easing,
        std::optional<double>  rotation = {});

    /**
     * @brief Select the timing passed to the playback clock.
     * @param values Endpoints and optional keyframes used by the tween.
     * @param options Original playback settings.
     * @return Timing with linear progress for keyframes, which apply easing locally.
     */
    [[nodiscard]] static AnimationOptions GetTiming(
        const AnimationValues&  values,
        const AnimationOptions& options) noexcept;

    /**
     * @brief Prepare momentum for an endpoint-only transform tween from two earlier samples.
     * @param before Matrix just before the previous tween's current position.
     * @param after Matrix just after that position.
     * @param interval Time separating the samples as a positive fraction of this tween's duration.
     * @return Velocity in the transform interpolation's coordinate space.
     * @pre The tween has a transform endpoint and no keyframes.
     */
    [[nodiscard]] AffineInterpolation::Velocity MeasureTransformVelocity(
        const SkMatrix& before,
        const SkMatrix& after,
        double          interval) noexcept;

    /**
     * @brief Merge animated fields into a sample without replacing fields already resolved.
     * @param sample Accumulator receiving only the remaining properties.
     * @param progress Eased endpoint progress or linear keyframe position, as set by GetTiming.
     * @param velocity Optional initial transform velocity for an interrupted spring.
     * @param weight Displacement factor at the current time for one unit of initial velocity.
     */
    void Sample(
        AnimationPose&                       sample,
        double                               progress,
        const AffineInterpolation::Velocity* velocity = nullptr,
        double                               weight   = 0) const noexcept;

    /**
     * @brief Apply all supplied properties in a single callback on the UI thread.
     * @param target Element receiving the sampled base properties.
     * @param values Sample containing the fields to apply.
     */
    static void Apply(Element& target, const AnimationPose& values);

private:

    /**
     * @brief Ordered start and end opacity, present only for an animated fade.
     */
    std::optional<std::pair<float, float>> opacity_;

    /**
     * @brief Layout width in logical pixels for this animation sample.
     */
    std::optional<std::pair<float, float>> width_;

    /**
     * @brief Layout height in logical pixels for this animation sample.
     */
    std::optional<std::pair<float, float>> height_;

    /**
     * @brief Prepared matrix interpolation, present only for an animated transform.
     */
    std::optional<AffineInterpolation> transform_;

    /**
     * @brief Immutable interpolation shared by callback copies for a keyframe animation.
     */
    std::shared_ptr<const AnimationKeyframeTween> keyframes_;
};

}

}

#endif
