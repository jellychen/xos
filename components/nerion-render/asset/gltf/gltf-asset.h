/**
 * @file gltf-asset.h
 * @brief A loaded glTF scene and the clips that target its nodes.
 */

#ifndef NXR_RENDER_ASSET_GLTF_GLTF_ASSET_H
#define NXR_RENDER_ASSET_GLTF_GLTF_ASSET_H

#include "../model/asset.h"

namespace XOS::Nerion {

/**
 * @brief Scene and clips returned by GLTFLoader.
 */
using GltfAsset = ModelAsset;

}  // namespace XOS::Nerion
#endif
