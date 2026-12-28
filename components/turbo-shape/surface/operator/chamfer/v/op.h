/**
 * @file op.h
 * @brief Op for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_CHAMFER_V_OP_H
#define TS_SURFACE_OPERATOR_CHAMFER_V_OP_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/containers/sparse-mask.h"
#include "surface/mesh.h"
#include "op-bevel-context.h"

namespace XOS::TS::Surface::Chamfer::V {

/**
 * @brief Applies chamfer editing operations to the active mesh.
 */
class OP final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Retains shared ownership of the mesh for the lifetime of this chamfer editing
     * operation.
     * @param mesh Shared mesh handle passed by reference.
     */
    OP(std::shared_ptr<Mesh>& mesh);

    /**
     * @brief Tests whether the operation is selected.
     * @param vertex Vertex handle in the active mesh.
     * @return True when the input is selected.
     */
    bool IsSelected(const Vertex& vertex) const;

    /**
     * @brief Checks for selected vertices.
     * @return True if selected vertices is available.
     */
    bool HasSelectedVertices() const;

    /**
     * @brief Adds the selected vertex.
     * @param vertex Vertex handle in the active mesh.
     */
    void AddSelectedVertex(const Vertex& vertex);

    /**
     * @brief Discards the current contents.
     */
    void Clear();

    /**
     * @brief Creates a bevel along the selected geometry.
     * @param offset Maximum distance traveled along any incident edge.
     * @return True if the requested operation succeeds.
     */
    bool Bevel(float offset);

    /** @brief Interactive bevel, saturating before the first incident edge collapses. */
    bool BevelClamped(float offset);

    /**
     * @brief Retrieves the context.
     * @return Shared ownership of the resulting operation bevel context.
     */
    std::shared_ptr<OPBevelContext> GetContext() const;

    /**
     * @brief Retrieves the inserted faces of the chamfer editing operation.
     * @return Borrowed inserted faces reference, valid while the underlying storage is unchanged.
     */
    const std::vector<Face>& InsertedFaces() const;

private:

    bool ApplyBevel(float offset, bool clamp);

    /**
     * @brief Applies the bevel vertex operation to the current selection.
     * @param vertex Vertex handle in the active mesh.
     * @param travel Precomputed displacements for a polygonal cap, null for degree two or three.
     * @param offset Displacement or starting offset.
     * @return True if the requested operation succeeds.
     */
    bool BevelVertex(const Vertex& vertex, float offset, const glm::vec3* travel);

    /**
     * @brief Surface mesh used by the current operation.
     */
    std::shared_ptr<Mesh> mesh_;

    /**
     * @brief Selected vertices in storage order.
     */
    std::vector<Vertex> selected_vertices_;

    /**
     * @brief Vertices bitset.
     */
    XOS::TS::Base::SparseMask vertices_bitset_;

    /**
     * @brief New insert faces in storage order.
     */
    std::vector<Face> new_insert_faces_;

    /**
     * @brief New insert edges in storage order.
     */
    std::vector<Halfedge> new_insert_edges_;

    /**
     * @brief Cache inserted vertices in storage order.
     */
    std::vector<Vertex> cache_inserted_vertices_;

    /**
     * @brief Cache inserted edges in storage order.
     */
    std::vector<Halfedge> cache_inserted_edges_;

    /**
     * @brief Shared ownership of the context.
     */
    std::shared_ptr<OPBevelContext> context_;
};

}

#endif
