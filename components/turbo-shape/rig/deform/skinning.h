/**
 * @file skinning.h
 * @brief Selects how the solved armature deforms a bound mesh.
 */

#ifndef TS_RIG_DEFORM_SKINNING_H
#define TS_RIG_DEFORM_SKINNING_H

#include <cstdint>

namespace XOS::TS::Rig {

/**
 * @brief Blending policy stored with the rig and its history.
 */
enum class Skinning : uint8_t {
    /**
     * @brief Weighted sum of deformed points, compatible with existing assets.
     */
    LINEAR,

    /**
     * @brief Blend rigid transforms as dual quaternions and stretch separately.
     */
    DUAL_QUATERNION
};

}

#endif
