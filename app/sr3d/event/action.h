/**
 * @file action.h
 * @brief Bridge declarative controls and their window-local command subscription.
 */

#ifndef APP_SR3D_EVENT_ACTION_H
#define APP_SR3D_EVENT_ACTION_H

#include "window.h"
#include "command.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Make an event publisher that does not retain the window controller.
 * @param events Channel for the active window.
 * @return Copyable publisher for declarative controls.
 */
[[nodiscard]] Dispatch ActionPublisher(const std::shared_ptr<WindowEvents>& events);

/**
 * @brief Receive window actions without exposing the controller to controls.
 * @param events Channel on the UI thread.
 * @param handler Controller action sink.
 * @return Registration owned by the controller.
 */
[[nodiscard]] Subscriber::Subscription ListenActions(WindowEvents& events, Dispatch handler);

}

#endif
