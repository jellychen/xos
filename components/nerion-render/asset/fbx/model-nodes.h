/**
 * @file model-nodes.h
 * @brief Scene nodes created for the original FBX Model IDs.
 */

#ifndef NXR_RENDER_ASSET_FBX_MODEL_NODES_H
#define NXR_RENDER_ASSET_FBX_MODEL_NODES_H

#include "../../scene/group.h"

#include <cstdint>
#include <unordered_map>

namespace XOS::Nerion::Detail::fbx {

/**
 * @brief Resolve joint and animation destinations without keeping them in the final loader state.
 */
using ModelNodes = std::unordered_map<std::int64_t, std::shared_ptr<Group>>;

}  // namespace XOS::Nerion::Detail::fbx
#endif
