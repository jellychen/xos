/**
 * @file v.h
 * @brief Present a compact navigator for one category of confirmed findings.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_INSPECTION_NAVIGATOR_V_H
#define APP_SR3D_COMPONENTS_MODULE_INSPECTION_NAVIGATOR_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Report the cursor in the set of retained source locations.
 * @param state Active document with a checked finding.
 * @return One-based position in the current category.
 */
[[nodiscard]] std::string FindingCount(const State& state);

/**
 * @brief Mount above the viewport, keeping the orbit gizmo and tool rail clear.
 * @param state Active inspection and motion preference.
 * @param send Window-local action publisher.
 * @param width Logical width of the viewport.
 * @return A floating strip with previous, next and return actions.
 */
[[nodiscard]] Node InspectionNavigator(const State& state, const Dispatch& send, float width);

}
#endif
