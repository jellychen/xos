/**
 * @file op.h
 * @brief Op for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_STATISTICS_OP_H
#define TS_SURFACE_OPERATOR_STATISTICS_OP_H

#include "base/require.h"
#include "base/containers/nonheap.h"
#include "base/math/vector.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface::StatisticsOps {

/**
 * @brief Applies statistics editing operations to the active mesh.
 */
class OP final : public XOS::TS::Base::Nonheap {
public:

    /**
     * @brief Retains shared ownership of the mesh for the lifetime of this statistics editing
     * operation.
     * @param mesh Shared mesh handle passed by reference.
     */
    OP(std::shared_ptr<Mesh>& mesh);

    /**
     * @brief Retrieves the count of vertices of the statistics editing operation.
     * @return Count of vertices.
     */
    size_t CountOfVertices() const;

    /**
     * @brief Retrieves the count of edges of the statistics editing operation.
     * @return Count of edges.
     */
    size_t CountOfEdges() const;

    /**
     * @brief Retrieves the count of faces of the statistics editing operation.
     * @return Count of faces.
     */
    size_t CountOfFaces() const;

    /**
     * @brief Retrieves the holes of the statistics editing operation.
     * @return Holes.
     */
    std::vector<Halfedge> Holes() const;

    /**
     * @brief Retrieves the vertex center of the statistics editing operation.
     * @return Vertex center.
     */
    glm::vec3 VertexCenter() const;

    /**
     * @brief Applies the vertex max distance operation to the current selection.
     * @param point Point in model coordinates.
     * @param distance Distance in model units.
     * @return Vertex max distance.
     */
    Vertex VertexMaxDistance(const glm::vec3& point, float* distance) const;

    /**
     * @brief Applies the vertex center operation to the current selection.
     * @param vertices Vertex data in traversal order.
     * @param count Number of entries to process.
     * @return Vertex center.
     */
    glm::vec3 VertexCenter(const Vertex* vertices, size_t count) const;

    /**
     * @brief Counts edge-connected face components in first-face order.
     * @param container Optional vector receiving new components with custom properties.
     * @return Number of components, or zero on empty or invalid input without appending.
     */
    size_t PropagateConnected(std::vector<std::shared_ptr<Mesh>>* container);

private:

    /**
     * @brief Surface mesh used by the current operation.
     */
    std::shared_ptr<Mesh>& mesh_;
};

}

#endif
