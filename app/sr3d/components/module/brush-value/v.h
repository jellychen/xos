/**
 * @file v.h
 * @brief Bind an editable brush value with one commit per drag or typed entry.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_BRUSH_VALUE_V_H
#define APP_SR3D_COMPONENTS_MODULE_BRUSH_VALUE_V_H
#include "../base/base.h"
#include "../base/state.h"
#include "app/sr3d/event/window.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Mirror transient adjustments in the mounted header.
 * @param root Current workspace surface.
 * @param events Window-local preview channel.
 * @return Subscription for this generation of slider fields.
 */
[[nodiscard]] Subscriber::Subscription BindBrushPreview(
    UI::ElementGroup&                    root,
    const std::shared_ptr<WindowEvents>& events);

/** @brief Bind an editable brush value with one commit per drag or typed entry. */
[[nodiscard]] Node BrushValue(
    Key             name,
    int             value,
    int             minimum,
    int             maximum,
    Key             unit,
    Command         command,
    const Dispatch& send);
}
#endif
