/**
 * @file v.h
 * @brief Keep repair actions within reach on short windows.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_REPAIR_ACTIONS_V_H
#define APP_SR3D_COMPONENTS_MODULE_REPAIR_ACTIONS_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Offer exactly one primary action for the current repair phase.
 * @param state Single-target workspace snapshot.
 * @param send Window-local action dispatcher.
 * @return A fixed action group outside the scrolling report.
 */
[[nodiscard]] Node RepairActions(const State& state, const Dispatch& send);

}

#endif
