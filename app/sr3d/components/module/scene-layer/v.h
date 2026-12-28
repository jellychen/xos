/**
 * @file v.h
 * @brief Composite a registered sample texture in a clipped viewport.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_SCENE_LAYER_V_H
#define APP_SR3D_COMPONENTS_MODULE_SCENE_LAYER_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Composite a registered sample texture in a clipped viewport.
 * @param name Resource name.
 * @param x Left offset in points.
 * @param y Top offset in points.
 * @param width Available width in logical points.
 * @param height Available height in logical points.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node SceneLayer(Key name, float x, float y, float width, float height);

}

#endif
