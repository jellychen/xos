/**
 * @file morph-bindings.h
 * @brief Maps authored FBX channel IDs to runtime instance controls.
 */

#ifndef NXR_RENDER_ASSET_FBX_MORPH_BINDINGS_H
#define NXR_RENDER_ASSET_FBX_MORPH_BINDINGS_H

#include "../../scene/morph-weights.h"

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <utility>

namespace XOS::Nerion::Detail::fbx {

/**
 * @brief Bind one source channel to every instance of its geometry and the logical weight index.
 */
using MorphBindings =
    std::unordered_multimap<std::int64_t, std::pair<std::shared_ptr<MorphWeights>, std::size_t>>;

}  // namespace XOS::Nerion::Detail::fbx
#endif
