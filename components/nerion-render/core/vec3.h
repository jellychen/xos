/**
 * @file vec3.h
 * @brief Cartesian position, direction, or Euler angle tuple. Use Set() to assign all axes.
 */

#ifndef NXR_RENDER_CORE_VEC3_H
#define NXR_RENDER_CORE_VEC3_H

#include <glm/vec3.hpp>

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

    /**
     * @brief Assign a GLM position or direction without changing axes or handedness.
     * @param vector Cartesian components in scene units.
     */
    void Set(glm::vec3 vector) noexcept {
        Set(vector.x, vector.y, vector.z);
    }

    /**
     * @brief Read this value for use in GLM expressions.
     * @return A vector in the original coordinate space.
     */
    [[nodiscard]] glm::vec3 ToGlm() const noexcept {
        return {x_, y_, z_};
    }
};

}  // namespace XOS::Nerion
#endif
