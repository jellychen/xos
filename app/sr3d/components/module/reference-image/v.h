/**
 * @file v.h
 * @brief Describe a non-printing reference in either object inspector.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_REFERENCE_IMAGE_V_H
#define APP_SR3D_COMPONENTS_MODULE_REFERENCE_IMAGE_V_H

#include "../base/base.h"
#include "../base/state.h"
#include "app/sr3d/event/window.h"

namespace XOS::Sr3d::Detail {

/** @brief Show the selected image, native dimensions and display controls. */
[[nodiscard]] Node ReferenceInfo(const State& state, const Dispatch& send);

/** @brief Forward drafts only from the mounted control in the owning document. */
void BindReference(
    UI::ElementGroup&                    root,
    const State&                         state,
    const std::shared_ptr<WindowEvents>& events);
}
#endif
