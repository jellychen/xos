/**
 * @file v.h
 * @brief Present actions at the pointer in a free dashboard viewport.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_MENU_V_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_MENU_V_H

#include "app/sr3d/event/window.h"
#include "app/sr3d/event/viewport-actions.h"
#include "include/core/SkPoint.h"

namespace XOS::UI {
class Element;
}

namespace XOS::Sr3d::Detail {

/**
 * @brief Open a document-local context menu with the native popup host.
 * @param anchor Dashboard containing the pointer.
 * @param point Click in dashboard coordinates.
 * @param events Window event channel for commands.
 * @param actions Selection capabilities for this dashboard.
 * @param animate Honor the window motion preference.
 */
void ShowDashboardMenu(
    UI::Element&                         anchor,
    SkPoint                              point,
    const std::shared_ptr<WindowEvents>& events,
    const ViewportActions&               actions,
    bool                                 animate);

}

#endif
