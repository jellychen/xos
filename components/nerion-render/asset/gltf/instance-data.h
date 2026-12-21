/**
 * @file instance-data.h
 * @brief Decode local placement data for one glTF mesh node.
 */

#ifndef NXR_RENDER_ASSET_GLTF_INSTANCE_DATA_H
#define NXR_RENDER_ASSET_GLTF_INSTANCE_DATA_H

#include <memory>

struct cgltf_node;

namespace XOS::Nerion {
class InstanceData;
}

namespace XOS::Nerion::Detail {

/**
 * @brief Construct shared placement data from a parsed and validated glTF node.
 * @param source Loaded glTF node whose accessors remain valid throughout the call.
 * @return Placement data for an instanced triangle node, or null for ordinary drawing.
 * @throws std::runtime_error If a transform or custom attribute cannot be decoded.
 */
[[nodiscard]] std::shared_ptr<InstanceData> LoadGltfInstanceData(const cgltf_node& source);

}  // namespace XOS::Nerion::Detail
#endif
