/**
 * @file op.h
 * @brief Op for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_UV_OP_H
#define TS_SURFACE_OPERATOR_UV_OP_H

#include "base/require.h"
#include "base/containers/nonheap.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface::UVOps {

/**
 * @brief Applies UV editing operations to the active mesh.
 */
class OP final : public XOS::TS::Base::Nonheap {
public:

    /**
     * @brief Initializes the UV editing operation from the supplied parameters.
     * @param mesh Shared mesh handle passed by reference.
     * @param copy Whether the input is copied into owned storage.
     */
    OP(std::shared_ptr<Mesh>& mesh, bool copy = true);

    /**
     * @brief Returns the mesh associated with this operation.
     * @return Borrowed mesh reference, valid while the underlying storage is unchanged.
     */
    const std::shared_ptr<Mesh>& GetMesh() const {
        return mesh_;
    }

    /**
     * @brief Checks for boundary.
     * @return True if boundary is available.
     */
    bool HasBoundary() const;

    /**
     * @brief Marks the requested UV seam only if every edge is live.
     * @param e Edge handle in the active mesh.
     * @return True if the requested operation succeeds.
     */
    bool MarkStitchedEdge(const Edge& e);

    /**
     * @brief Marks the requested UV seam only if every edge is live.
     * @param e Edge handle in the active mesh.
     * @param count Number of entries to process.
     * @return True if the requested operation succeeds.
     */
    bool MarkStitchedEdge(const Edge* e, size_t count);

    /**
     * @brief Opens the marked seams by splitting incident vertex fans.
     * @return True if the requested operation succeeds.
     */
    bool BreakThrough();

    /**
     * @brief Opens the marked seams by splitting incident vertex fans.
     * @param v Vertex handle in the active mesh.
     * @return True if the requested operation succeeds.
     */
    bool BreakThrough(const Vertex v);

    /**
     * @brief Computes a planar parameterization of the selected faces.
     * @return True if the requested operation succeeds.
     */
    bool Unfold();

private:

    /**
     * @brief Surface mesh used by the current operation.
     */
    std::shared_ptr<Mesh> mesh_;

    /**
     * @brief Whether the current instance has stitched.
     */
    bool has_stitched_ = false;

    /**
     * @brief Flag controlling edge stitched.
     */
    EdgeProperty<bool> edge_stitched_;

    /**
     * @brief Vertex related.
     */
    VertexProperty<int> vertex_related_;
};

}

#endif
