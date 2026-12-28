/**
 * @file v.h
 * @brief Present and bind the optical controls of a single render workspace.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_CAMERA_SETTINGS_V_H
#define APP_SR3D_COMPONENTS_MODULE_CAMERA_SETTINGS_V_H

#include "../base/base.h"
#include "../base/state.h"
#include "../../../event/window.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Build a compact lens inspector with projection, presets and linked angle controls.
 * @param state Current document and lens.
 * @param send Window-local action publisher.
 * @return Detached section for the render inspector.
 */
[[nodiscard]] Node CameraSettings(const State& state, const Dispatch& send);
/** @brief Reuse the horizontal angle control with viewport-local optics. */
[[nodiscard]] Node SurfaceLens(const State& state, const Dispatch& send);

/**
 * @brief Bind the mounted fields without retaining the document or the view hierarchy.
 * @param root Mounted workspace containing the optional inspector.
 * @param state Committed document snapshot for cancellation.
 * @param aspect Actual image width divided by height, including fixed output framing.
 * @param events Synchronous window channel for previews and completed edits.
 * @return Subscription for subsequent changes to the displayed image aspect.
 */
[[nodiscard]] Subscriber::Subscription BindCameraSettings(
    UI::ElementGroup&                    root,
    const State&                         state,
    float                                aspect,
    const std::shared_ptr<WindowEvents>& events);

}

#endif
