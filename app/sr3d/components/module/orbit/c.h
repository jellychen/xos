/**
 * @file c.h
 * @brief Present the precision orbit panel for one document.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_ORBIT_C_H
#define APP_SR3D_COMPONENTS_MODULE_ORBIT_C_H

#include "m.h"
#include "app/sr3d/event/action.h"
#include "components/ui/view/base/element-group.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Open the precision panel when the viewport allows free navigation.
 */
class OrbitController final {
public:

    /**
     * @brief Subscribe without referencing the gizmo, renderer or window controller.
     * @param events Per-window bus for commands, navigation policy and camera updates.
     * @param surface Persistent native host for the popup.
     */
    OrbitController(const std::shared_ptr<WindowEvents>& events, UI::ElementGroup& surface);

private:

    /**
     * @brief Presentation-only mirror and the two document subscriptions.
     */
    std::shared_ptr<Orbit>   orbit_;
    bool                     enabled_ = false;
    bool                     animate_ = false;
    Subscriber::Subscription policy_;
    Subscriber::Subscription commands_;
};

}

#endif
