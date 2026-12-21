/**
 * @file track.h
 * @brief Keyframes targeting a node transform or its morph weights.
 */

#ifndef NXR_RENDER_ANIMATION_TRACK_H
#define NXR_RENDER_ANIMATION_TRACK_H

#include "../scene/object-3d.h"
#include "../scene/morph-weights.h"

namespace XOS::Nerion {

/**
 * @brief Sample an animation property without owning the node or its morph state.
 */
struct AnimationTrack {
    /**
     * @brief Node property addressed by the track.
     */
    enum class Property {
        POSITION,
        ROTATION,
        SCALE,
        MORPH_WEIGHTS
    };

    /**
     * @brief Keyframe interpolation rule.
     */
    enum class Interpolation {
        STEP,
        LINEAR,
        CUBIC_SPLINE
    };

    /**
     * @brief Scene node to update.
     */
    std::weak_ptr<Object3D> node_;

    /**
     * @brief Translation, rotation, scale, or morph influences.
     */
    Property property_{};

    /**
     * @brief How samples between keyframes are evaluated.
     */
    Interpolation interpolation_{Interpolation::LINEAR};

    /**
     * @brief Nondecreasing sampling times in seconds.
     * @details When times coincide, the first key is the incoming endpoint and the last
     *          key is the value at the timestamp and the outgoing endpoint.
     */
    std::vector<float> times_;

    /**
     * @brief Values, or tangent/value/tangent triples for a cubic spline.
     */
    std::vector<std::array<float, 4>> keys_;

    /**
     * @brief Weight state shared by the primitives attached to the animated node.
     */
    std::weak_ptr<MorphWeights> morph_;

    /**
     * @brief Packed scalar samples in track order, with grouped tangents for cubic curves.
     */
    std::vector<float> weight_keys_;

    /**
     * @brief Destination of each keyed weight. Empty means every target in geometry order.
     */
    std::vector<std::size_t> morph_indices_;
};

}  // namespace XOS::Nerion
#endif
