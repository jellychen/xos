/**
 * @file v.h
 * @brief Declare a file selection row for image-based lighting.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_PANORAMA_CELL_V_H
#define APP_SR3D_COMPONENTS_MODULE_PANORAMA_CELL_V_H

#include "../base/base.h"
#include "../base/state.h"
#include "app/sr3d/event/window.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Present a full-width panorama or the empty image target.
 * @param state Committed lighting and file status.
 * @param send Window action publisher.
 * @return The interactive image preview.
 */
[[nodiscard]] Node PanoramaCell(const State& state, const Dispatch& send);

/**
 * @brief Follow temporary light edits while the visible inspector is mounted.
 * @param root Active surface containing the preview.
 * @param events Document-local bus.
 * @return A disposable subscription with a weak reference to the mounted image.
 */
[[nodiscard]] Subscriber::Subscription BindPanorama(
    UI::ElementGroup&                    root,
    const std::shared_ptr<WindowEvents>& events);

}
#endif
