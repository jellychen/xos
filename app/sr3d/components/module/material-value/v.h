/**
 * @file v.h
 * @brief Shared bounded PBR setting cell.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_MATERIAL_VALUE_V_H
#define APP_SR3D_COMPONENTS_MODULE_MATERIAL_VALUE_V_H
#include "../base/base.h"
#include "app/sr3d/model/finish.h"

namespace XOS::Sr3d::Detail {
/** @brief Compose a slider or color well with its optional map action. */
[[nodiscard]] Node MaterialValue(const Finish& finish, Channel key, const Dispatch& send);
}
#endif
