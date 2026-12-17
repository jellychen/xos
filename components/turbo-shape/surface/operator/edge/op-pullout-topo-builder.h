/**
 * @file op-pullout-topo-builder.h
 * @brief Op pullout topo builder for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_EDGE_OP_PULLOUT_TOPO_BUILDER_H
#define TS_SURFACE_OPERATOR_EDGE_OP_PULLOUT_TOPO_BUILDER_H

#include "base/require.h"
#include "base/containers/flat-set.h"
#include "base/containers/noncopyable.h"
#include "surface/mesh.h"
#include "op-pullout-halfedge-preprocess.h"

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief operation pullout topo builder for edge editing.
 */
class OPPulloutTopoBuilder final : public XOS::TS::Base::Noncopyable {
    friend class OP;

public:

    /**
     * @brief Retains shared ownership of the mesh for the lifetime of this operation pullout topo
     * builder.
     * @param mesh Shared mesh handle.
     */
    OPPulloutTopoBuilder(std::shared_ptr<Mesh> mesh);

    /**
     * @brief Creates a new inserted vertices.
     * @return Borrowed new inserted vertices reference, valid while the underlying storage is
     *     unchanged.
     */
    const std::vector<Vertex>& NewInsertedVertices() const;

    /**
     * @brief Creates a new inserted faces.
     * @return Borrowed new inserted faces reference, valid while the underlying storage is
     *     unchanged.
     */
    const std::vector<Face>& NewInsertedFaces() const;

    /**
     * @brief Creates a new border edges.
     * @return Borrowed new border edges reference, valid while the underlying storage is
     *     unchanged.
     */
    const std::vector<Edge>& NewBorderEdges() const;

    /**
     * @brief Evaluates the prepared topology using the supplied positions.
     * @param partitions Partitions.
     * @return True if the requested operation succeeds.
     */
    bool Exec(const std::vector<OPPulloutHalfedgePreprocess::Partition>& partitions);

private:

    /**
     * @brief Vertex data in storage order.
     */
    std::vector<Vertex> vertices_;

    /**
     * @brief Polygon data in face order.
     */
    std::vector<Face> faces_;

    /**
     * @brief Edges in storage order.
     */
    std::vector<Edge> edges_;

    /**
     * @brief Shared ownership of the related mesh.
     */
    std::shared_ptr<Mesh> related_mesh_;
};

}

#endif
