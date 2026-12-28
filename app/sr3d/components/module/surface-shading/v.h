/**
 * @file v.h
 * @brief Object-mode shading controls for the current mesh selection.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_SURFACE_SHADING_V_H
#define APP_SR3D_COMPONENTS_MODULE_SURFACE_SHADING_V_H

#include "../base/base.h"
#include "../base/state.h"
#include "app/sr3d/event/window.h"

namespace XOS::Sr3d::Detail {

/** @brief Build a compact mode selector and the automatic shading angle field. */
[[nodiscard]] Node ShadingCell(const State& state, const Dispatch& send);

/** @brief Preview only on the current document channel. The field sends one command on commit. */
void BindShading(
    UI::ElementGroup&                    root,
    const State&                         state,
    const std::shared_ptr<WindowEvents>& events);

}

#endif
