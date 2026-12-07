/**
 * @file group.h
 * @brief Transform-only node. Use it to move, rotate or hide a group of child objects together.
 */

#ifndef NXR_SCENE_GROUP_H
#define NXR_SCENE_GROUP_H

#include "object-3d.h"

namespace XOS::Nerion {

/**
 * @brief Transform-only node. Use it to move, rotate or hide a group of child objects together.
 */
class Group final : public Object3D {};

}  // namespace XOS::Nerion
#endif
