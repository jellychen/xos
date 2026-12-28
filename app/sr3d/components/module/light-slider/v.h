/**
 * @file v.h
 * @brief Coordinate live numeric lighting controls with the window bus.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_LIGHT_SLIDER_V_H
#define APP_SR3D_COMPONENTS_MODULE_LIGHT_SLIDER_V_H
#include "../base/base.h"
#include "../base/state.h"
#include "app/sr3d/event/window.h"

namespace XOS::Sr3d::Detail {
/**
 * @brief Make one labeled integer scrubber with optional keyboard entry.
 * @param key Localized caption.
 * @param value Initial display value.
 * @param minimum Smallest accepted input.
 * @param maximum Largest accepted input.
 * @param unit Readout suffix.
 * @param command History-producing action.
 * @param send Window publisher.
 * @param enabled Allow pointer and keyboard input.
 * @return One inspector row.
 */
[[nodiscard]] Node LightSlider(
    Key             key,
    int             value,
    int             minimum,
    int             maximum,
    Key             unit,
    Command         command,
    const Dispatch& send,
    bool            enabled = true);

/**
 * @brief Attach preview callbacks only to controls present in the current generation.
 * @param root Mounted inspector hierarchy.
 * @param state Immutable starting values.
 * @param events Document-local channel.
 * @return Live dashboard-to-inspector connection for the current mount.
 */
Subscriber::Subscription BindLightSliders(
    UI::ElementGroup&                    root,
    const State&                         state,
    const std::shared_ptr<WindowEvents>& events);
}
#endif
