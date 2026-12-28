/**
 * @file navigation.h
 * @brief Describe the navigation policy without exposing an editor or renderer.
 */

#ifndef APP_SR3D_EVENT_NAVIGATION_H
#define APP_SR3D_EVENT_NAVIGATION_H

#include "viewport-actions.h"
#include "command.h"
#include <optional>

namespace XOS::Sr3d::Detail {

/**
 * @brief Window policy published on attachment and after workspace changes.
 */
struct NavigationChanged {
    /**
     * @brief Free camera input is available in the current workspace.
     */
    bool enabled_;
    /**
     * @brief Honor the window's reduced-motion preference.
     */
    bool animate_;
    /**
     * @brief Establish a fresh undo boundary after a geometry replacement.
     */
    bool reset_history_;
    /**
     * @brief Allow unmodified primary drags to pan in the camera plane.
     */
    bool hand_ = false;
    /**
     * @brief Selection domain and permitted actions for this workspace.
     */
    ViewportActions actions_;
    /** @brief Tool action on a stationary secondary click. A drag still orbits. */
    std::optional<Command> surface_click_;
    /** @brief Only mesh editing borrows an orthographic lens for the six standard views. */
    bool standard_views_ = false;
};

}

#endif
