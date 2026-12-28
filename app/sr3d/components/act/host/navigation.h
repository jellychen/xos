/**
 * @file navigation.h
 * @brief Create typed controllers for each owner-modal window.
 */

#ifndef APP_SR3D_COMPONENTS_ACT_HOST_NAVIGATION_H
#define APP_SR3D_COMPONENTS_ACT_HOST_NAVIGATION_H

#include "../../module/base/base.h"
#include "app/sr3d/event/window.h"
#include "../image-export/m.h"
#include "app/sr3d/model/project-part.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Check whether an event opens a window.
 * @param command Intent delivered to the owner.
 * @return True for a supported modal route.
 */
[[nodiscard]] bool IsDialog(Command command);

/**
 * @brief Open the requested form with shared desktop conventions.
 * @param app Application that owns the native windows.
 * @param options Owner and graphics preferences for this dialog.
 * @param command Intent delivered to the owner.
 * @param route Command destination.
 */
void OpenDialog(
    UI::Application&         app,
    const UI::WindowOptions& options,
    Command                  command,
    const Dispatch&          route,
    Project                  project = {},
    int                      fontIndex = -1,
    ImageExportModel         image = {},
    std::string              title = {},
    const std::shared_ptr<WindowEvents>& owner = {});

}

#endif
