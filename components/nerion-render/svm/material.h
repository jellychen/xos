/**
 * @file material.h
 * @brief Compile constant subnetworks and texture bindings to native surfaces.
 */

#ifndef NXR_NERION_RENDER_SVM_MATERIAL_H
#define NXR_NERION_RENDER_SVM_MATERIAL_H

#include "compiled-graph.h"
#include "bake-cache.h"
#include "../scene/material/surface.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Resolve the graph's surface in dependency order.
 * @param graph Unpublished program in dependency order.
 * @param size Working resolution of varying expressions.
 * @param bakes Cache of the previous publication, replaced on success.
 * @return Native material with all required texture bindings.
 * @throws std::domain_error When the requested lobes or inputs cannot be represented.
 */
[[nodiscard]] MeshMaterial CompileSurface(CompiledGraph& graph, PixelSize size, BakeCache& bakes);

}

#endif
