/**
 * @file vertex-inset.h
 * @brief Vertex inset for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_CHAMFER_E_VERTEX_INSET_H
#define TS_SURFACE_OPERATOR_CHAMFER_E_VERTEX_INSET_H

#include "surface/mesh.h"

#include <span>
#include <variant>
#include <vector>

namespace XOS::TS::Surface::Chamfer::E {

using InsetOrderEntry = std::variant<Vertex, std::vector<Vertex>>;

using InsetLayerItem = std::variant<Vertex, std::vector<Vertex>>;

using InsetLayer = std::vector<InsetLayerItem>;

using InsetLayerStack = std::vector<InsetLayer>;

/**
 * @brief Creates the inset subdivide vertices.
 * @param mesh Surface mesh borrowed for the operation.
 * @param orderEntries Order entries.
 * @param segmentsCount Number of segments along the generated profile.
 * @param targetPosition Target position.
 * @param newFaces New faces.
 * @return Create inset subdivide vertices.
 */
InsetLayerStack CreateInsetSubdivideVertices(
    Mesh*                            mesh,
    std::span<const InsetOrderEntry> orderEntries,
    size_t                           segmentsCount,
    const Point*                     targetPosition,
    std::vector<Face>*               newFaces);

/**
 * @brief Updates the inset subdivide vertices.
 * @param mesh Surface mesh borrowed for the operation.
 * @param layers Layers.
 * @param segmentsCount Number of segments along the generated profile.
 * @param targetPosition Target position.
 * @param objectWorld Object world or null when omitted.
 */
void UpdateInsetSubdivideVertices(
    Mesh*            mesh,
    InsetLayerStack* layers,
    size_t           segmentsCount,
    const Point*     targetPosition,
    const glm::mat4* objectWorld = nullptr);

}

#endif
