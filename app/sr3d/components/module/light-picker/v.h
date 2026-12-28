/**
 * @file v.h
 * @brief Render a nonmodal lighting color inspector.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_LIGHT_PICKER_V_H
#define APP_SR3D_COMPONENTS_MODULE_LIGHT_PICKER_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {
/**
 * @brief Open a temporary RGB and HSV editor for the originating light well.
 * @param state Initial color and current selection.
 * @param send Window-local publisher.
 * @return Picker content without a modal window.
 */
[[nodiscard]] Node LightPicker(const State& state, const Dispatch& send);
}
#endif
