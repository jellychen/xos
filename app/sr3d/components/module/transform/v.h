/**
 * @file v.h
 * @brief Organize transform values by axis.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_TRANSFORM_V_H
#define APP_SR3D_COMPONENTS_MODULE_TRANSFORM_V_H

#include "../base/base.h"
#include "../base/state.h"
#include "app/sr3d/event/window.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Organize transform values by axis.
 * @param state Selected document roots and their preferred orientation.
 * @param send Window command publisher.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node Transform(const State& state, const Dispatch& send);

/**
 * @brief Bind the currently mounted property cells to the dashboard's numeric snapshots.
 * @param root Workspace containing the transform section.
 * @param events Per-document UI event channel.
 * @return Subscription to replace when the workspace is rebuilt.
 */
[[nodiscard]] Subscriber::Subscription BindTransform(
    UI::ElementGroup&                    root,
    const std::shared_ptr<WindowEvents>& events);

}

#endif
