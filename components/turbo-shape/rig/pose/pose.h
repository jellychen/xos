/**
 * @file pose.h
 * @brief Defines the channels of one local pose.
 */

#ifndef TS_RIG_POSE_POSE_H
#define TS_RIG_POSE_POSE_H

#include "rig/animation/interpolation.h"

#include <optional>
#include <array>
#include <memory>

#include <glm/gtc/quaternion.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Rig {

/**
 * @brief Local animation channels relative to a bone's rest frame.
 */
struct Pose {
    // Per-axis overrides on authored keys only. Time handles are fractions of
    // the adjacent interval, values are offsets in native channel units.
    struct Shape {
        glm::dvec2 in_{1. / 3., 0}, out_{1. / 3., 0};
        bool       bezier_ = false;
        bool       keyed_  = true;
    };

    using Curves = std::array<Shape, 9>;

    /**
     * @brief Offset in unscaled local mesh units.
     */
    glm::dvec3 translation_{0.0};

    /**
     * @brief XYZ Euler angles in radians, retaining full rotations between keys.
     */
    glm::dvec3 rotation_{0.0};

    /**
     * @brief Positive local scale factors.
     */
    glm::dvec3 scale_{1.0};

    /**
     * @brief Explicit local rotation overriding XYZ. Either endpoint selects shortest-arc SLERP.
     */
    std::optional<glm::dquat> quaternion_ = std::nullopt;

    /**
     * @brief Timing curve from this key to the next.
     */
    Interpolation                 interpolation_ = Interpolation::LINEAR;
    std::shared_ptr<const Curves> curves_;

    [[nodiscard]] double Channel(int axis) const {
        if (axis < 3) {
            return translation_[axis];
        }
        if (axis < 6) {
            return (quaternion_ ? glm::eulerAngles(*quaternion_) : rotation_)[axis - 3];
        }
        return scale_[axis - 6];
    }

    void SetChannel(int axis, double value) {
        if (axis >= 3 && axis < 6 && quaternion_) {
            rotation_ = glm::eulerAngles(*quaternion_);
            quaternion_.reset();
        }
        (axis < 3 ? translation_ : axis < 6 ? rotation_ : scale_)[axis % 3] = value;
    }

    [[nodiscard]] Shape Handle(int axis) const {
        return curves_ ? (*curves_)[axis] : Shape{};
    }
};

}

#endif
