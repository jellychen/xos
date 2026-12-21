/**
 * @file clip-reader.h
 * @brief Converts connected FBX animation stacks to NXR mixer clips.
 */

#ifndef NXR_RENDER_ASSET_FBX_CLIP_READER_H
#define NXR_RENDER_ASSET_FBX_CLIP_READER_H

#include "fbx-loader.h"
#include "graph.h"
#include "model-nodes.h"
#include "morph-bindings.h"

namespace XOS::Nerion::Detail::fbx {

/**
 * @brief Build playable clips with weak references to the loaded scene's targets.
 * @param graph Parsed scene and animation connections.
 * @param nodes Resolved FBX models, including joint and mesh nodes.
 * @param morphs Bound FBX channel identities and instance weight destinations.
 * @param range Animation stack range selection.
 * @return Named clips in authored stack order.
 */
[[nodiscard]] std::vector<std::shared_ptr<const AnimationClip>> ReadClips(
    const Graph&         graph,
    const ModelNodes&    nodes,
    const MorphBindings& morphs,
    FBXLoader::ClipRange range);

}  // namespace XOS::Nerion::Detail::fbx
#endif
