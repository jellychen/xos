/**
 * @file op-merge-topology.cc
 * @brief Op merge topology for halfedge mesh.
 */

#include "op-merge-topology.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::TS::Surface::VertexOps {

namespace MergeDetail {

/**
 * @brief Calculates the polygon metrics.
 * @param mesh Surface mesh borrowed for the operation.
 * @param vertices Vertex data in traversal order.
 * @param result Destination for the result.
 * @return True if the requested operation succeeds.
 */
bool CalculatePolygonMetrics(
    const Mesh*                   mesh,
    const std::span<const Vertex> vertices,
    PolygonMetrics*               result) {
    return CalculatePolygonMetricsWithOverride(mesh, vertices, Vertex(), nullptr, result);
}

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
    const Mesh*                   mesh,
    const std::span<const Vertex> vertices,
    const Vertex                  overrideVertex,
    const Point*                  overridePosition,
    PolygonMetrics*               result) {
    if (!mesh || !result || vertices.size() < 3) {
        return false;
    }
    const bool hasOverride = overrideVertex.IsValid();
    if (hasOverride && !overridePosition) {
        return false;
    }

    PolygonMetrics metrics;
    for (size_t index = 0; index < vertices.size(); ++index) {
        const auto current           = vertices[index];
        const auto next              = vertices[(index + 1) % vertices.size()];
        const bool currentIsOverride = hasOverride && current == overrideVertex;
        const bool nextIsOverride    = hasOverride && next == overrideVertex;
        if ((!currentIsOverride && !mesh->Available(current)) ||
            (!nextIsOverride && !mesh->Available(next))) {
            return false;
        }

        const auto& point     = currentIsOverride ? *overridePosition : mesh->GetPosition(current);
        const auto& nextPoint = nextIsOverride ? *overridePosition : mesh->GetPosition(next);
        metrics.normal_.x += static_cast<double>(point[1] - nextPoint[1]) *
                             static_cast<double>(point[2] + nextPoint[2]);
        metrics.normal_.y += static_cast<double>(point[2] - nextPoint[2]) *
                             static_cast<double>(point[0] + nextPoint[0]);
        metrics.normal_.z += static_cast<double>(point[0] - nextPoint[0]) *
                             static_cast<double>(point[1] + nextPoint[1]);

        const auto delta = point - nextPoint;
        metrics.max_edge_squared_ =
            std::max(metrics.max_edge_squared_, static_cast<double>(Sqrnorm(delta)));
    }

    if (!std::isfinite(metrics.normal_.x) || !std::isfinite(metrics.normal_.y) ||
        !std::isfinite(metrics.normal_.z) || !std::isfinite(metrics.max_edge_squared_)) {
        return false;
    }

    *result = metrics;
    return true;
}

/**
 * @brief Tests whether the vertex editing is non degenerate.
 * @param metrics Metrics.
 * @return True when the input is non degenerate.
 */
bool IsNonDegenerate(const PolygonMetrics* metrics) {
    if (!metrics || metrics->max_edge_squared_ <= 0.0 ||
        !std::isfinite(metrics->max_edge_squared_)) {
        return false;
    }

    const double tolerance     = 64.0 * std::numeric_limits<Scalar>::epsilon();
    const double normalSquared = glm::dot(metrics->normal_, metrics->normal_);
    return std::isfinite(normalSquared) && normalSquared > tolerance * tolerance *
                                                               metrics->max_edge_squared_ *
                                                               metrics->max_edge_squared_;
}

/**
 * @brief Checks for one manifold fan.
 * @param mesh Surface mesh borrowed for the operation.
 * @param vertex Vertex handle in the active mesh.
 * @param incidentEdges Incident edges.
 * @return True if one manifold fan is available.
 */
bool HasOneManifoldFan(const Mesh* mesh, const Vertex vertex, const size_t incidentEdges) {
    return mesh && mesh->Available(vertex) && mesh->IsManifold(vertex) &&
           mesh->Valence(vertex) == incidentEdges;
}

}

}
