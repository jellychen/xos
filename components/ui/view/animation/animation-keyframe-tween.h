/**
 * @file animation-keyframe-tween.h
 * @brief Caches interpolation segments for typed keyframe sequences.
 */

#ifndef NXR_UI_VIEW_ANIMATION_KEYFRAME_TWEEN_H
#define NXR_UI_VIEW_ANIMATION_KEYFRAME_TWEEN_H

#include "affine-interpolation.h"
#include "animation-pose.h"
#include "animation-values.h"

#include <utility>
#include <vector>

namespace XOS::UI::Detail {

/**
 * @brief Samples sparse properties independently on the same normalized playback clock.
 */
class AnimationKeyframeTween final {
public:

    /**
     * @brief Compile ordered segments against the target's captured pose.
     * @param current Current values for all properties owned by the tween.
     * @param values Valid endpoints and keyframes.
     * @param easing Default easing for segments without an explicit easing.
     */
    AnimationKeyframeTween(
        const AnimationPose&   current,
        const AnimationValues& values,
        const Easing&          easing);

    /**
     * @brief Fill the unresolved properties owned by this tween.
     * @param sample Accumulator that can already contain a more recent clip's values.
     * @param progress Linear position in the current traversal, from zero to one.
     */
    void Sample(AnimationPose& sample, double progress) const noexcept;

private:

    /**
     * @brief Interpolator with a nonempty interval and cached segment easing.
     */
    template <class Interpolation>
    struct Segment {
        /**
         * @brief Inclusive normalized start of this interval.
         */
        double start_;

        /**
         * @brief Inclusive normalized end of this interval.
         */
        double end_;

        /**
         * @brief Easing applied to the interval's local progress.
         */
        Easing easing_;

        /**
         * @brief Resolved endpoints or the prepared path between two matrices.
         */
        Interpolation interpolation_;
    };

    /**
     * @brief Opacity segments in increasing end order, empty when this property is omitted.
     */
    std::vector<Segment<std::pair<float, float>>> opacity_;

    /**
     * @brief Affine segments in increasing end order, empty when this property is omitted.
     */
    std::vector<Segment<AffineInterpolation>> transform_;

    /**
     * @brief Layout width in logical pixels for this animation sample.
     */
    std::vector<Segment<std::pair<float, float>>> width_;

    /**
     * @brief Layout height in logical pixels for this animation sample.
     */
    std::vector<Segment<std::pair<float, float>>> height_;
};

}

#endif
