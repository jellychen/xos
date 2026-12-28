/**
 * @file v.h
 * @brief Select a vertex color or face label and run masked surface edits.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_SCULPT_PAINT_V_H
#define APP_SR3D_COMPONENTS_MODULE_SCULPT_PAINT_V_H
#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {
/** @brief Select a vertex color or face label and run masked surface edits. */
[[nodiscard]] Node SculptPaint(const State& state, const Dispatch& send);
}
#endif
