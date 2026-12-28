/**
 * @file v.h
 * @brief Mount a window-local orientation widget with six native axis buttons.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_GIZMO_V_H
#define APP_SR3D_COMPONENTS_MODULE_GIZMO_V_H

#include "../base/base.h"
#include "app/sr3d/event/basis.h"
#include "app/sr3d/event/window.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Project camera snapshots onto a screen-aligned axis guide.
 */
class ViewGizmo final : public UI::ElementGroup {
public:

    /**
     * @brief Bind the buttons to their own document channel.
     * @param events Window-local event source.
     */
    explicit ViewGizmo(const std::shared_ptr<WindowEvents>& events);

    /**
     * @brief Repaint retained hollow endpoints without moving their hit areas.
     */
    void RefreshAppearance();
    /**
     * @brief Pin the widget inside the canvas, independent of inspector width.
     * @param canvas Canvas in logical coordinates.
     * @param available Whether the active projection allows free navigation.
     */
    void Present(const SkRect& canvas, bool available);

private:

    /**
     * @brief Project six endpoint positions and resolve depth overlaps.
     * @param pose Current camera pose.
     */
    void Project(const OrbitPose& pose);
    /**
     * @brief Draw stems behind the interactive SVG endpoints.
     * @param canvas Local drawing target.
     * @param bounds Local element rectangle.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;
    /** @brief Native buttons in positive XYZ then negative XYZ order. */
    std::array<std::shared_ptr<UI::Element>, 6> buttons_;
    /** @brief Screen displacements from the center for the positive axes. */
    std::array<SkPoint, 3> offsets_{};
    /**
     * @brief Shared back-to-front ordering for stems, SVG markers and hit tests.
     */
    std::array<int, 6> order_{};
    /**
     * @brief Retain the label on a near negative disc while it obscures the positive letter.
     */
    std::array<bool, 3> labeled_{};
    /** @brief Remove this listener before releasing controls. */
    Subscriber::Subscription camera_;
};

}

#endif
