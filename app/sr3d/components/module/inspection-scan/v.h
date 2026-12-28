/**
 * @file v.h
 * @brief Visualize the three ordered diagnostic passes without affecting the scene.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_INSPECTION_SCAN_V_H
#define APP_SR3D_COMPONENTS_MODULE_INSPECTION_SCAN_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Calculate the duration of one demonstration pass.
 * @param state Active inspection type and motion preference.
 * @return Milliseconds before the next sample result.
 */
int ScanDuration(const State& state);

/**
 * @brief Present an ordered inspection queue with one active job.
 * @param state Current pass and result type.
 * @return Sidebar content.
 */
Node ScanTasks(const State& state);

/**
 * @brief Place the scanning band in a clipped canvas overlay.
 * @param state Current task.
 * @param width Canvas width.
 * @param height Canvas height.
 * @return Noninteractive visual overlay.
 */
Node ScanOverlay(const State& state, float width, float height);

/**
 * @brief Synchronize beam travel and progress with one inspection task.
 * @param root Mounted workspace.
 * @param state Current inspection sequence.
 * @param elapsed Milliseconds since the current pass began.
 */
void AnimateScan(UI::ElementGroup& root, const State& state, float elapsed);

}

#endif
