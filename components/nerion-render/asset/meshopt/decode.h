/**
 * @file decode.h
 * @brief Decode one validated meshopt buffer view into cgltf-owned storage.
 */

#ifndef NXR_RENDER_ASSET_MESHOPT_DECODE_H
#define NXR_RENDER_ASSET_MESHOPT_DECODE_H

#include "view.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Decode the loaded stream and apply its authored attribute filter.
 * @param file Asset whose allocator will own the decompressed bytes.
 * @param job Validated layout with the source buffer and destination view.
 */
void DecodeMeshoptView(cgltf_data& file, const MeshoptView& job);

}  // namespace XOS::Nerion::Detail
#endif
