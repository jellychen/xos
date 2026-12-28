/**
 * @file v.h
 * @brief Declare the mesh inspector's selection and picking card.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_EDIT_PICKING_V_H
#define APP_SR3D_COMPONENTS_MODULE_EDIT_PICKING_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/** @brief Present the current selection or knife depth policy. */
[[nodiscard]] Node EditPicking(const State& state, const Dispatch& send);

}
#endif
