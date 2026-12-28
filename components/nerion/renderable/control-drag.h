/**
 * @file control-drag.h
 * @brief Reversible local transform editing from a captured pointer.
 */

#ifndef NXR_RENDERABLE_CONTROL_DRAG_H
#define NXR_RENDERABLE_CONTROL_DRAG_H

#include "control-layout.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Own one gesture's reference frame without retaining the target or its parent.
 */
struct ControlDrag {
    /**
     * @brief Frozen inverse projection, pointer identifier and selected constraint.
     */
    ControlLayout                 layout_;
    std::optional<CameraViewport> view_;
    std::uint64_t                 pointer_id_{};
    ControlHandle                 handle_{};

    /**
     * @brief Initial and most recently accepted pointer offsets in logical pixels.
     */
    glm::vec2 start_{};
    glm::vec2 last_{};

    /**
     * @brief Translation grab offset, initial polar angle, accumulated angle and scale ratio.
     */
    glm::vec3 offset_{};
    float     angle_{};
    double    sweep_{};
    float     stretch_{1};

    /**
     * @brief Signed angular gain along a rotation arc viewed edge-on.
     */
    glm::vec2 slide_{};

    /**
     * @brief Parent identity and initial map from parent coordinates to world coordinates.
     */
    std::optional<std::uint64_t> parent_id_;
    glm::mat4                    parent_{1};

    /**
     * @brief Endpoints and original node transform for a directed segment edit.
     */
    Vec3      start_point_;
    Vec3      end_point_;
    glm::mat4 segment_frame_{1};

    /**
     * @brief Preserve the authored representation, including an explicit affine matrix.
     */
    Vec3                                 position_;
    Vec3                                 rotation_;
    Vec3                                 scale_;
    std::optional<std::array<float, 4>>  quaternion_;
    std::optional<std::array<float, 16>> matrix_;
    glm::mat4                            rotation_basis_{1};

    /**
     * @brief Validate the selected constraint and save the initial pose.
     * @param target Selected node.
     * @param point Logical position from the top left.
     * @param pointerId Identifier acquiring capture.
     * @return True when a visible, invertible handle was selected.
     */
    [[nodiscard]] bool Begin(const Object3D& target, glm::vec2 point, std::uint64_t pointerId);

    /**
     * @brief Detect reparenting or movement of the initial reference frame.
     * @param target Selected node.
     * @return True while the original parent space still applies.
     */
    [[nodiscard]] bool Matches(const Object3D& target) const;

    /**
     * @brief Update exactly the captured degree of freedom.
     * @param target Selected node in its original parent space.
     * @param point New logical position.
     * @return True when the sample was accepted.
     */
    [[nodiscard]] bool Apply(Object3D& target, glm::vec2 point);

    /**
     * @brief Revert the affected property without disturbing unrelated node state.
     * @param target Selected node in the original parent.
     */
    void Restore(Object3D& target) const noexcept;
};

}

#endif
