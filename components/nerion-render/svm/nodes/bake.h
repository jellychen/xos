/**
 * @file bake.h
 * @brief Reduce a material subgraph into an immutable texture binding.
 */

#ifndef NXR_NERION_RENDER_SVM_NODES_BAKE_H
#define NXR_NERION_RENDER_SVM_NODES_BAKE_H

#include "../compiled-graph.h"
#include "../baked-map.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Evaluate the dependencies of one texture or a packed material parameter pair.
 * @param graph Frozen nodes in dependency order.
 * @param sink Synthetic consumer with a color, height or packed surface parameter.
 * @param size Positive dimensions in pixels, up to 4096 per dimension.
 * @param forward Filter spectral inputs for the raster path.
 * @return Repeating linear texture with the decoding scale for signed derivatives.
 * @throws std::invalid_argument For an invalid extent.
 * @throws std::domain_error For nonfinite results or invalid value operations.
 */
[[nodiscard]] BakedMap
Bake(const CompiledGraph& graph, const ShaderNode& sink, PixelSize size, bool forward = false);

}

#endif
