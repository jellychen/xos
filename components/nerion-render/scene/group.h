/**
 * @file group.h
 * @brief Group transform and render priority shared by child nodes.
 */

#ifndef NXR_RENDER_SCENE_GROUP_H
#define NXR_RENDER_SCENE_GROUP_H

#include "object-3d.h"

namespace XOS::Nerion {

/**
 * @brief Move, rotate, hide, or assign a primary render priority to a subtree.
 */
class Group final : public Object3D {};

}  // namespace XOS::Nerion
#endif
