/**
 * @file vec3.h
 * @brief Cartesian position, direction, or Euler angle tuple. Use Set() to assign all axes.
 */

#ifndef NXR_CORE_VEC3_H
#define NXR_CORE_VEC3_H

namespace XOS::Nerion {

/**
 * @brief Cartesian position, direction, or Euler angle tuple. Use Set() to assign all axes.
 */
struct Vec3 {
    /**
     * @brief X component.
     */
    float x_{};

    /**
     * @brief Y component.
     */
    float y_{};

    /**
     * @brief Z component.
     */
    float z_{};

    /**
     * @brief Replace each component with the corresponding supplied value.
     * @param xValue Replacement X component.
     * @param yValue Replacement Y component.
     * @param zValue Replacement Z component.
     */
    void Set(float xValue, float yValue, float zValue) noexcept {
        *this = {xValue, yValue, zValue};
    }
};

}  // namespace XOS::Nerion
#endif
