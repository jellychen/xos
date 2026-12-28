/**
 * @file v.h
 * @brief Type-specific inspector for one selected scene object.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_OBJECT_INFO_V_H
#define APP_SR3D_COMPONENTS_MODULE_OBJECT_INFO_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Present source geometry or editable mesh counts without querying the renderer.
 * @param state Single selected object in object mode.
 * @param send Window command publisher.
 * @return Inspector section.
 */
[[nodiscard]] Node ObjectInfo(const State& state, const Dispatch& send);

}
#endif
