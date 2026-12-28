/**
 * @file v.h
 * @brief Control closure scope without modifying the current mesh.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_REPAIR_SCOPE_V_H
#define APP_SR3D_COMPONENTS_MODULE_REPAIR_SCOPE_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Diameter of the active opening for lightweight next and previous navigation.
 * @param state Current report and locator cursor.
 * @return Millimeters rounded for display only.
 */
[[nodiscard]] std::string OpeningLabel(const State& state);

/**
 * @brief Choose whole repair, one focused opening or all openings below a physical limit.
 * @param state Document-local inspection and scope.
 * @param send Window action dispatcher.
 * @return Compact group for the repair inspector.
 */
[[nodiscard]] Node RepairScope(const State& state, const Dispatch& send);

}
#endif
