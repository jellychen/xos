/**
 * @file v.h
 * @brief Offer a single next action without covering the model.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_REPAIR_GUIDE_V_H
#define APP_SR3D_COMPONENTS_MODULE_REPAIR_GUIDE_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Connect the inspection shortcut, defect targets and before/after labels.
 * @param state Active workflow and selection.
 * @param send Commands owned by the main controller.
 * @param canvas Renderer bounds in client points.
 * @return Overlay positioned in the canvas coordinate system.
 */
Node RepairGuide(const State& state, const Dispatch& send, const SkRect& canvas);

}

#endif
