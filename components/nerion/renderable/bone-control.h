/**
 * @file bone-control.h
 * @brief Mesh-local bone handles and drag constraints shared by all render devices.
 */
#ifndef NXR_RENDERABLE_BONE_CONTROL_H
#define NXR_RENDERABLE_BONE_CONTROL_H
#include "../scene/camera/viewport.h"
#include <glm/glm.hpp>
#include <optional>
#include <array>
#include <span>

namespace XOS::Nerion {
struct BoneControl {
    glm::vec3                head_{}, tail_{};
    int                      parent_ = -1;
    std::optional<glm::vec3> goal_, pole_;
    glm::mat3                basis_{1};
    // Connection is determined in the rest armature, never by projected overlap.
    bool connected_ = false, selected_ = false;

    // Editor overlays only. Controls and picking share the same projected contour.
    bool widget_ = false, hidden_ = false;
    int  side_ = 0;

    enum class Form {
        AUTO,
        LIMB,
        MASTER,
        PELVIS,
        CHEST,
        HEAD,
        HAND,
        FOOT
    };

    struct Style {
        Form form_ = Form::AUTO;
        int  tint_ = 0, group_ = 0, size_ = 100, shift_ = 0;
        bool operator==(const Style&) const = default;
    };

    Style style_{};
    bool  configure_ = false;
    int   target_    = -1;

    struct Shape {
        std::array<glm::vec2, 32> rim_;
        float                     Distance(glm::vec2 p) const;
    };

    Shape                  Widget(glm::vec2 head, glm::vec2 tail) const;
    static constexpr float kViewRadius = 58.f;

    enum class Tool {
        MOVE,
        ROTATE,
        SCALE
    };

    [[nodiscard]] Tool Resolve(Tool tool) const {
        if (goal_) {
            return Tool::MOVE;
        }
        return connected_ && tool == Tool::MOVE ? Tool::ROTATE : tool;
    }

    /** @brief Local Y follows the bone. Roll is measured in the XZ plane. */
    static glm::mat3 RestBasis(glm::vec3 head, glm::vec3 tail, float roll);

    /** @brief Projected principal circles. The same samples drive drawing and picking. */
    static constexpr float kRingRadius = 46.f;

    struct Arc {
        std::array<glm::vec3, 65> points_;
        /** @brief Test the segment ending at this sample, for both rendering and picking. */
        [[nodiscard]] bool Visible(size_t end) const;
    };

    [[nodiscard]] std::array<Arc, 3> Rings(const Detail::CameraViewport&, const glm::mat4&) const;

    enum Part {
        NONE,
        SHAFT,
        HEAD,
        TAIL,
        GOAL,
        POLE,
        RING,
        ARROW,
        SCALE_HANDLE,
        VIEW_RING
    };

    struct Hit {
        int       index_ = -1;
        Part      part_  = NONE;
        glm::vec2 pivot_{};
        int       axis_ = -1;
        glm::vec2 tangent_{};
        float     pixels_per_unit_ = 0;
    };

    struct Arrow {
        glm::vec2 direction_{};
        float     pixels_per_unit_ = 0;
    };

    /** @brief Project mesh-space unit axes at a joint, keeping handles screen-sized. */
    [[nodiscard]] std::array<Arrow, 3> Arrows(
        const Detail::CameraViewport&,
        const glm::mat4&,
        const glm::mat3& basis = glm::mat3(1)) const;
    static constexpr float kArrowLength = 60.f;

    /** @brief Project the three local scale handles. Y follows the bone up to its tip. */
    [[nodiscard]] std::array<glm::vec2, 3> ScaleHandles(
        const Detail::CameraViewport&,
        const glm::mat4&) const;

    struct Ray {
        glm::dvec3 origin_, direction_;
    };

    /** @brief Project local joints to logical pixels in the active viewport. */
    static std::optional<glm::vec2>
                      Project(const Detail::CameraViewport&, const glm::mat4&, glm::vec3);
    static Ray        LocalRay(const Detail::CameraViewport&, const glm::mat4&, glm::vec2);
    static glm::dvec3 Travel(const Detail::CameraViewport&, const glm::mat4&, glm::vec3, glm::vec2);
    /** @brief Test goals and joints before the projected tapered bone. */
    static Hit Pick(
        std::span<const BoneControl>,
        int  active,
        bool pose,
        const Detail::CameraViewport&,
        const glm::mat4&,
        glm::vec2,
        Tool tool = Tool::ROTATE);
};
}
#endif
