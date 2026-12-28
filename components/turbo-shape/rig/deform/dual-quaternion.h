/**
 * @file dual-quaternion.h
 * @brief Prepares the rigid and stretch components of a skinning transform.
 */

#ifndef TS_RIG_DEFORM_DUAL_QUATERNION_H
#define TS_RIG_DEFORM_DUAL_QUATERNION_H

#include "rig/binding/weights.h"
#include "rig/pose/bone-transform.h"

#include <span>

namespace XOS::TS::Rig::Detail {

/**
 * @brief Unit dual quaternion and optional change of shape about a bind head.
 */
struct DualQuaternion {
    /**
     * @brief Unit rotation and translation encoded in its dual part.
     */
    glm::dquat real_{1, 0, 0, 0};
    glm::dquat dual_{0, 0, 0, 0};

    /**
     * @brief Additive pre-rotation affine displacement, zero on rigid bones.
     */
    glm::dmat3 stretch_{0};
    glm::dvec3 offset_{0};
    bool       scaled_ = false;
};

/**
 * @brief Separates the rigid movement of a joint from its linear deformation.
 * @param frame Solved bone in mesh space.
 * @param head Rest head about which any stretch acts.
 * @param output Fresh palette entry.
 * @return False if there is no numerically usable proper rotation.
 */
[[nodiscard]] bool
MakeDual(const BoneTransform& frame, const glm::dvec3& head, DualQuaternion& output);

/**
 * @brief Blends an ordered, normalized sparse row without allocating memory.
 * @param rest Original position.
 * @param row Nonempty influences with positive total support.
 * @param palette Decomposed bone transforms.
 * @return Posed position in mesh space.
 */
[[nodiscard]] glm::dvec3 DualBlend(
    const glm::dvec3&               rest,
    std::span<const Influence>      row,
    std::span<const DualQuaternion> palette);

}

#endif
