/**
 * @file v.h
 * @brief Present the three independent brush symmetry switches.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_MIRROR_AXES_V_H
#define APP_SR3D_COMPONENTS_MODULE_MIRROR_AXES_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Present the three independent brush symmetry switches.
 * @param state Current brush constraints.
 * @param send Workspace command sink.
 * @return Detached layout declaration.
 */
[[nodiscard]] Node MirrorAxes(const State& state, const Dispatch& send);

}

#endif
