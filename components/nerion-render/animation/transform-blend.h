/**
 * @file transform-blend.h
 * @brief Accumulate absolute poses and additive deltas for a node transform property.
 */

#ifndef NXR_RENDER_ANIMATION_TRANSFORM_BLEND_H
#define NXR_RENDER_ANIMATION_TRANSFORM_BLEND_H

#include "track.h"

#include <glm/vec4.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Mix one translation, scale, or rotation against its pre-playback value.
 */
struct TransformBlend {
    /**
     * @brief Value captured before the first contributing action starts.
     */
    glm::vec4 original_{0};
    /**
     * @brief Normalized weighted result at the current sample time.
     */
    glm::vec4 value_{0};
    /**
     * @brief Weighted delta for this sample, as a vector offset or an ordered rotation product.
     */
    glm::vec4 additive_{0};
    /**
     * @brief Sum of the current actions' weights for this property.
     */
    double weight_{};
    /**
     * @brief Whether an additive track contributed to this sample.
     */
    bool has_additive_{};
    /**
     * @brief Number of active tracks keeping the original value alive.
     */
    std::size_t users_{};
    /**
     * @brief Whether the original value must be applied before the accumulator is discarded.
     */
    bool captured_{};
    /**
     * @brief Whether restoring the original rotation should set its quaternion override.
     */
    bool original_quaternion_{};
    /**
     * @brief Exact authored quaternion when it was present before playback.
     */
    std::array<float, 4> authored_quaternion_{};

    /**
     * @brief Bind a track and capture the original value on first use.
     * @param node Live target of the track.
     * @param property Translation, scale or rotation to read from the target.
     */
    void Claim(const Object3D& node, AnimationTrack::Property property);

    /**
     * @brief Accumulate one interpolated key without writing the property yet.
     * @param property Determines whether to blend vectors or normalized rotations.
     * @param sample Interpolated key in XYZW order for rotations.
     * @param weight Positive contribution relative to other actions.
     * @param additive True when the sample describes a delta rather than an absolute value.
     */
    void Add(AnimationTrack::Property property, glm::vec4 sample, double weight, bool additive);

    /**
     * @brief Publish the current sample or restore the pre-playback value.
     * @param node Live target of the tracks.
     * @param property Animation property receiving the result.
     */
    void Commit(Object3D& node, AnimationTrack::Property property);
};

}  // namespace XOS::Nerion::Detail
#endif
