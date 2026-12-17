/**
 * @file shrink-wrap.h
 * @brief Local-space projection and displacement controls for surface shrink wrapping.
 */

#ifndef TS_SURFACE_OPERATOR_DEFORMATION_SHRINK_WRAP_H
#define TS_SURFACE_OPERATOR_DEFORMATION_SHRINK_WRAP_H

#include <span>

#include <glm/vec3.hpp>

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief Selects the target primitive and distance metric.
 */
enum class ShrinkMethod {
    /**
     * @brief Closest point of any target triangle, including its boundary.
     */
    NEAREST_SURFACE,

    /**
     * @brief Closest forward or backward intersection along a chosen direction.
     */
    PROJECT,

    /**
     * @brief Closest individual target vertex.
     */
    NEAREST_VERTEX
};

/**
 * @brief Defines how the target normal determines the side and offset of a surface hit.
 */
enum class ShrinkMode {
    /**
     * @brief Retain the side of the original point.
     */
    ON_SURFACE,

    /**
     * @brief Enforce a minimum inward distance.
     */
    INSIDE,

    /**
     * @brief Enforce a minimum outward distance.
     */
    OUTSIDE,

    /**
     * @brief Always move to the specified outward distance.
     */
    OUTSIDE_SURFACE,

    /**
     * @brief Offset along the interpolated target normal.
     */
    ABOVE_SURFACE
};

/**
 * @brief Parameters for a single projection between meshes in one coordinate system.
 */
struct ShrinkWrapOptions {
    /**
     * @brief Target search policy. Nearest vertex ignores the surface side mode.
     */
    ShrinkMethod method_ = ShrinkMethod::NEAREST_SURFACE;

    /**
     * @brief Offset and side policy for surface hits.
     */
    ShrinkMode mode_ = ShrinkMode::ON_SURFACE;

    /**
     * @brief Signed distance in local model units.
     */
    float offset_ = 0;

    /**
     * @brief Projection axis. A zero vector selects the source vertex normal.
     */
    glm::vec3 axis_{0};

    /**
     * @brief Maximum ray length in model units, zero for unlimited.
     */
    float limit_ = 0;

    /**
     * @brief Enable forward rays and optionally reverse rays in projection mode.
     */
    bool positive_ = true, negative_ = false;

    /**
     * @brief Optional weights in [0,1] indexed by physical vertex slot, borrowed during the call.
     */
    std::span<const float> weights_;

    /**
     * @brief Complement each supplied weight before blending the projected position.
     */
    bool invert_ = false;
};

}

#endif
