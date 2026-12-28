/**
 * @file control-layout.h
 * @brief Local axes, screen projection and inverse drag constraints.
 */

#ifndef NXR_RENDERABLE_CONTROL_LAYOUT_H
#define NXR_RENDERABLE_CONTROL_LAYOUT_H

#include "control-paths.h"
#include "axis.h"
#include "../scene/camera/viewport.h"

#include <glm/mat3x3.hpp>
#include <glm/mat4x4.hpp>

#include <optional>

namespace XOS::Nerion::Detail {

/**
 * @brief Freeze the view at pointer down to prevent an edit from moving its own constraint.
 */
struct ControlLayout {
    /**
     * @brief Logical handle geometry and pivot position relative to the view's top left.
     */
    ControlPaths handles_;
    glm::vec2    center_{};

    /**
     * @brief World pivot, camera forward and inverse parent linear transform.
     */
    glm::vec3 pivot_{};
    glm::vec3 forward_{};

    /**
     * @brief Eye depth at the anchor and at the directed segment's second endpoint.
     */
    float     eye_depth_{};
    float     end_depth_{};
    glm::mat3 to_parent_{1};

    /**
     * @brief World unit axes and the world distance of a one-pixel screen drag at the pivot.
     */
    glm::mat3 axes_{1};
    glm::vec3 right_{};
    glm::vec3 down_{};

    /**
     * @brief Projective Jacobian columns and relative depth per world unit for exact inversion.
     */
    std::array<glm::vec2, 3> slopes_{};
    glm::vec3                depth_{};

    /**
     * @brief Project an object's origin and directions with its live parent and camera.
     * @param target Selected object.
     * @param view Resolved camera including its zoom and tile bounds.
     * @param segment Optional directed segment with two independently projected endpoints.
     * @return False when the object cannot be stably manipulated in this projection.
     */
    [[nodiscard]] bool
    Project(const Object3D& target, const CameraViewport& view, const Axis* segment = nullptr);

    /**
     * @brief Resolve axis or plane coordinates by intersecting the pointer projection.
     * @param handle Translation constraint selected at pointer down.
     * @param point Pointer relative to the initial pivot, in logical pixels.
     * @return Offset in parent space or no value for a parallel or behind-camera ray.
     */
    [[nodiscard]] std::optional<glm::vec3> Offset(ControlHandle handle, glm::vec2 point) const;

    /**
     * @brief Undo the projected ellipse to measure a local turn.
     * @param axis Index of the axis normal to the rotation plane.
     * @param point Pointer relative to the pivot, in logical pixels.
     * @return Signed angle in radians or no value too close to the pivot.
     */
    [[nodiscard]] std::optional<float> Angle(int axis, glm::vec2 point) const;
};

}

#endif
