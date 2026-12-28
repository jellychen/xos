/**
 * @file v.h
 * @brief Adjust the shared mask and choose which side receives a brush stroke.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_SCULPT_MASK_V_H
#define APP_SR3D_COMPONENTS_MODULE_SCULPT_MASK_V_H
#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {
/** @brief Adjust the shared mask and choose which side receives a brush stroke. */
[[nodiscard]] Node SculptMask(const State& state, const Dispatch& send);
}
#endif
