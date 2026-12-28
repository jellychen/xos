/**
 * @file v.h
 * @brief Select a view-only sculpt material.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_SCULPT_MATCAP_V_H
#define APP_SR3D_COMPONENTS_MODULE_SCULPT_MATCAP_V_H
#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {
/** @brief Select a view-only sculpt material. */
[[nodiscard]] Node SculptMatcap(const State& state, const Dispatch& send);
/** @brief Use the same hover and keyboard behavior for the larger surface palette. */
[[nodiscard]] Node SurfaceMatcaps(const State& state, const Dispatch& send);
}
#endif
