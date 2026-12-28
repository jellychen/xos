/**
 * @file v.h
 * @brief Shared texture mapping controls for the selected object's material.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_MATERIAL_UV_V_H
#define APP_SR3D_COMPONENTS_MODULE_MATERIAL_UV_V_H

#include "../base/base.h"
#include "app/sr3d/model/finish.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Build an independent UV inspector.
 * @param finish Current mapping values for the selected object.
 * @param send Window-scoped command publisher.
 * @return A rounded section with both scale axes and rotation.
 */
[[nodiscard]] Node MaterialUV(const Finish& finish, const Dispatch& send);

}
#endif
