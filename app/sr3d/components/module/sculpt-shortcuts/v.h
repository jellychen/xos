/**
 * @file v.h
 * @brief Access mask, face group and paint tools even when the brush rail is scrolled.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_SCULPT_SHORTCUTS_V_H
#define APP_SR3D_COMPONENTS_MODULE_SCULPT_SHORTCUTS_V_H
#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {
/**
 * @brief Adapt quick actions to the header or a dedicated inspector row.
 * @param state Active brush.
 * @param send Window command publisher.
 * @param captions Use short captions when the row spans the inspector.
 * @return Three actions sharing one selection state with the brush rail.
 */
[[nodiscard]] Node SculptShortcuts(const State& state, const Dispatch& send, bool captions = false);
}
#endif
