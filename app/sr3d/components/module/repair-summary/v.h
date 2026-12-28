/**
 * @file v.h
 * @brief Summarize the selected mesh and review the proposed repair.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_REPAIR_SUMMARY_V_H
#define APP_SR3D_COMPONENTS_MODULE_REPAIR_SUMMARY_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Name the active object without showing a second editable scene hierarchy.
 * @param state Workspace with a single eligible mesh.
 * @return A compact target strip for the fixed inspector slot.
 */
[[nodiscard]] Node RepairTarget(const State& state);

/**
 * @brief Explain the effect of the next action and the scope of the measured results.
 * @param state Active document and verified repair report.
 * @param send Window-local action publisher.
 * @return A scrollable set of contextual controls.
 */
[[nodiscard]] Node RepairSummary(const State& state, const Dispatch& send);

}

#endif
