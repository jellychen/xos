/**
 * @file v.h
 * @brief Recycled scene outline rows.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_SCENE_CELL_V_H
#define APP_SR3D_COMPONENTS_MODULE_SCENE_CELL_V_H
#include "../base/base.h"
#include "../scene-branch/v.h"
#include "app/sr3d/event/scene-changed.h"
#include "app/sr3d/event/scene-request.h"

namespace XOS::Sr3d::Detail {
using SceneAction = std::function<void(SceneRequest::Kind)>;
/** @brief Declare a single visible row and its independently hit-tested controls. */
[[nodiscard]] Node SceneCell(
    const SceneChanged& scene,
    const SceneRow&     row,
    const SceneBranch&  branch,
    float               width,
    const SceneAction&  action);
}
#endif
