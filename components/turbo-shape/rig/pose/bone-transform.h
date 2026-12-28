/**
 * @file bone-transform.h
 * @brief Exposes solved bone frames for editor drawing and deformation.
 */

#ifndef TS_RIG_POSE_BONE_TRANSFORM_H
#define TS_RIG_POSE_BONE_TRANSFORM_H

#include <glm/gtc/quaternion.hpp>
#include <glm/mat4x4.hpp>

namespace XOS::TS::Rig {

/**
 * @brief Evaluated bone in mesh coordinates. Animation channels remain independently editable.
 */
struct BoneTransform {
    /**
     * @brief Posed joint and tip positions.
     */
    glm::dvec3 head_{0};
    glm::dvec3 tail_{0};

    /**
     * @brief Current bone-local to mesh matrix, with the origin at the head.
     */
    glm::dmat4 matrix_{1};

    /**
     * @brief Rest mesh to posed mesh transform for this bone's influence.
     */
    glm::dmat4 deformation_{1};

    /**
     * @brief Solved rotation relative to the parent and the rest frame.
     */
    glm::dquat rotation_{1, 0, 0, 0};
};

}

#endif
