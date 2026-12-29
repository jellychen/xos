/**
 * @file direct-animation.h
 * @brief Preserves transform momentum when a component animation is interrupted.
 */

#ifndef NXR_UI_VIEW_ANIMATION_DIRECT_ANIMATION_H
#define NXR_UI_VIEW_ANIMATION_DIRECT_ANIMATION_H

#include "animation-tween.h"
#include <functional>

namespace XOS::UI::Detail {

/**
 * @brief Samples a single forward traversal and remembers the last applied pose for retargeting.
 */
class DirectAnimation final {
public:

    /**
     * @brief Prepare a forward transform tween and optionally continue another tween's motion.
     * @param current Current base pose of the animated element.
     * @param values Validated endpoints or keyframes containing a transform.
     * @param options Original timing with a valid duration.
     * @param previous Active tween to continue, or null. A predecessor requires a spring with
     * an implicit start and an explicit endpoint without keyframes.
     * @param rotation Rotation applied to the content.
     * @param update Update.
     */
    DirectAnimation(
        const AnimationPose&                  current,
        const AnimationValues&                values,
        const AnimationOptions&               options,
        const DirectAnimation*                previous,
        std::optional<double>                 rotation = {},
        std::function<void(Element&, double)> update   = {});

    /**
     * @brief Apply the current pose and save its playhead position.
     * @param target Element that owns the animation.
     * @param position Linear fraction of the forward traversal.
     */
    void operator()(Element& target, double position);

private:

    /**
     * @brief Evaluate a pose without applying it or altering playback state.
     * @param position Linear fraction of the traversal.
     * @param eased Eased.
     * @return Resolved animated properties.
     */
    [[nodiscard]] AnimationPose Sample(double position, double* eased = nullptr) const noexcept;

    /**
     * @brief Retains the original endpoint or keyframe interpolation.
     */
    AnimationTween tween_;

    /**
     * @brief Endpoint curve, or linear progress for locally eased keyframes.
     */
    Easing easing_;

    /**
     * @brief Traversal duration used to convert momentum between tweens.
     */
    std::chrono::milliseconds duration_;

    /**
     * @brief Transform velocity inherited from a prior animation, when present.
     */
    std::optional<AffineInterpolation::Velocity> velocity_;

    /**
     * @brief Last applied linear playhead, or the starting pose with inherited motion.
     */
    std::optional<double> position_;

    /**
     * @brief Callback used by the direct animation to handle update.
     */
    std::function<void(Element&, double)> update_;
};

}

#endif
