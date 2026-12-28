/**
 * @file v.h
 * @brief Recall brushes without searching the rail.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_RECENT_BRUSHES_V_H
#define APP_SR3D_COMPONENTS_MODULE_RECENT_BRUSHES_V_H
#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {
/** @brief Recall brushes without searching the rail. */
[[nodiscard]] Node RecentBrushes(const State& state, const Dispatch& send);
}
#endif
