/**
 * @file op-merge-topology.h
 * @brief Op merge topology for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_VERTEX_OP_MERGE_TOPOLOGY_H
#define TS_SURFACE_OPERATOR_VERTEX_OP_MERGE_TOPOLOGY_H

#include "surface/mesh.h"

#include <span>

namespace XOS::TS::Surface::VertexOps {

namespace MergeDetail {

/**
 * @brief Polygon metrics for vertex editing.
 */
struct PolygonMetrics {
    /**
     * @brief Normal direction in model space.
     */
    glm::dvec3 normal_{0.0};

    /**
     * @brief Maximum edge squared.
     */
    double max_edge_squared_ = 0.0;
};

/**
 * @brief Calculates the polygon metrics.
 * @param mesh Surface mesh borrowed for the operation.
 * @param vertices Vertex data in traversal order.
 * @param result Destination for the result.
 * @return True if the requested operation succeeds.
 */
bool CalculatePolygonMetrics(
    const Mesh*             mesh,
    std::span<const Vertex> vertices,
    PolygonMetrics*         result);

/**
 * @brief Calculates the polygon metrics with override.
 * @param mesh Surface mesh borrowed for the operation.
 * @param vertices Vertex data in traversal order.
 * @param overrideVertex Override vertex.
 * @param overridePosition Override position.
 * @param result Destination for the result.
 * @return True if the requested operation succeeds.
 */
bool CalculatePolygonMetricsWithOverride(
    const Mesh*             mesh,
    std::span<const Vertex> vertices,
    Vertex                  overrideVertex,
    const Point*            overridePosition,
    PolygonMetrics*         result);

/**
 * @brief Tests whether the vertex editing is non degenerate.
 * @param metrics Metrics.
 * @return True when the input is non degenerate.
 */
bool IsNonDegenerate(const PolygonMetrics* metrics);

/**
 * @brief Checks for one manifold fan.
 * @param mesh Surface mesh borrowed for the operation.
 * @param vertex Vertex handle in the active mesh.
 * @param incidentEdges Incident edges.
 * @return True if one manifold fan is available.
 */
bool HasOneManifoldFan(const Mesh* mesh, Vertex vertex, size_t incidentEdges);

}

}

#endif
