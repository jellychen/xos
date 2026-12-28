/**
 * @file v.h
 * @brief Present a single-mesh inspection summary.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_DIAGNOSTICS_V_H
#define APP_SR3D_COMPONENTS_MODULE_DIAGNOSTICS_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Present a single-mesh inspection summary.
 * @param state One editable mesh in the object or repair inspector.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node Diagnostics(const State& state, const Dispatch& send);

/**
 * @brief Bring an offscreen report into view after its content has settled.
 * @param root Current workspace root.
 * @param animate Whether the window permits motion.
 */
void RevealInspection(UI::ElementGroup& root, bool animate);

}

#endif
