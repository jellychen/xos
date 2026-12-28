/**
 * @file light-motion.h
 * @brief Edit lamp dimensions independently of the position Transformer.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_LIGHT_MOTION_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_LIGHT_MOTION_H

#include "app/sr3d/model/lamp.h"
#include "components/nerion/renderable/light-grip.h"
#include "components/nerion/renderable/control-handle.h"
#include "components/nerion/scene/camera/viewport.h"
#include <glm/vec3.hpp>

namespace XOS::Sr3d::Detail {

/** @brief Lamp and grip under the pointer, independent of any UI labels. */
struct LightFeedback {
    Nerion::LightGrip grip_;
    Lamp              lamp_;
    int               index_    = -1;
    bool              dragging_ = false;
    /**
     * @brief Selected symbols guide the user to the Transformer or an offscreen focus action.
     */
    bool selected_ = false;
    /**
     * @brief Optional translation constraint. The native control owns this interaction.
     */
    Nerion::ControlHandle handle_ = Nerion::ControlHandle::NONE;
};

/**
 * @brief Stable pointer-down snapshot. All samples are relative to this pose.
 */
struct LightMotion {
    /**
     * @brief Initial lamp, selected attribute grip and logical pointer coordinates.
     */
    Lamp              lamp_;
    Nerion::LightGrip grip_;
    glm::vec2         start_;
    /** @brief World displacement for one pixel at the captured depth. */
    glm::vec3 right_{}, down_{};
    /** @brief The pressed symbol may belong to a lamp outside the current selection. */
    int  index_    = -1;
    bool dragging_ = false;
    bool snap_     = false;
    /** @brief Once fine aiming starts, releasing Shift must not jump to another depth. */
    bool precise_ = false;

    /**
     * @brief Freeze the screen basis once, before the first preview changes the emitter.
     * @param view Camera used to draw the guide.
     */
    void CapturePlane(const Nerion::Detail::CameraViewport& view);

    /**
     * @brief Aim through a precise world point while keeping the source fixed.
     * @param target New world-space aim.
     * @return Updated lamp with the original energy calibration.
     */
    [[nodiscard]] Lamp Aim(std::array<float, 3> target) const;

    /**
     * @brief Evaluate one sample without accumulating rounding or modifying the document.
     * @param pointer Precision-adjusted logical point.
     * @return Bounded lamp properties for preview and commit.
     */
    [[nodiscard]] Lamp Evaluate(glm::vec2 pointer) const;
};

}
#endif
