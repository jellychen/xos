/**
 * @file bone.h
 * @brief Describes one rest bone in the bound mesh coordinate system.
 */

#ifndef TS_RIG_ARMATURE_BONE_H
#define TS_RIG_ARMATURE_BONE_H

#include <cstdint>
#include <string>

#include <glm/vec3.hpp>

namespace XOS::TS::Rig {

/**
 * @brief Index in a parent-first armature. IDs survive changes to the mesh.
 */
using BoneId = uint32_t;

/**
 * @brief Sentinel for a root bone without a parent.
 */
inline constexpr BoneId kNoBone = UINT32_MAX;

/**
 * @brief Defines an oriented +Y segment. Children may keep an offset from their parent.
 */
struct Bone {
    /**
     * @brief Display label, independent of the index used for binding.
     */
    std::string name_;

    /**
     * @brief Joint and tip in mesh-local rest coordinates.
     */
    glm::dvec3 head_{0.0};
    glm::dvec3 tail_{0.0, 1.0, 0.0};

    /**
     * @brief Earlier bone in the same armature, or kNoBone for a root.
     */
    BoneId parent_ = kNoBone;

    /**
     * @brief Additional local twist about the segment in radians.
     */
    double roll_ = 0;
    // An offset parent can coincide with its child without sharing a joint.
    bool keep_offset_ = false;
};

}

#endif
