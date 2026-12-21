/**
 * @file mesh-builder.h
 * @brief Converts FBX control points and layer elements into immutable NXR triangle buffers.
 */

#ifndef NXR_RENDER_ASSET_FBX_MESH_BUILDER_H
#define NXR_RENDER_ASSET_FBX_MESH_BUILDER_H

#include "material-library.h"
#include "model-nodes.h"
#include "morph-bindings.h"

namespace XOS::Nerion::Detail::fbx {

/**
 * @brief Attach the model's material groups and shared joint palettes to its scene node.
 * @param graph Parsed file connections.
 * @param nodes Scene model nodes indexed by FBX IDs.
 * @param model FBX model that receives the geometry.
 * @param geometry Source mesh geometry.
 * @param materials Importer material cache.
 * @param morphBindings Output map from FBX channels to the mesh instance's morph weights.
 */
void BuildMesh(
    const Graph&      graph,
    const ModelNodes& nodes,
    const Element&    model,
    const Element&    geometry,
    MaterialLibrary&  materials,
    MorphBindings&    morphBindings);

}  // namespace XOS::Nerion::Detail::fbx
#endif
