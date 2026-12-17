/**
 * @file op.h
 * @brief Op for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_CHAMFER_E_OP_H
#define TS_SURFACE_OPERATOR_CHAMFER_E_OP_H

#include "base/containers/noncopyable.h"
#include "base/containers/sparse-mask.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface::Chamfer::E {

/**
 * @brief Bevel options for chamfer editing.
 */
struct BevelOptions {
    /**
     * @brief Horizontal extent.
     */
    float width_ = 0.0f;

    /**
     * @brief Number of segments entries.
     */
    size_t segments_count_ = 1;

    /**
     * @brief Flag controlling clamp overlap.
     */
    bool clamp_overlap_ = true;

    /**
     * @brief Object world.
     */
    glm::mat4 object_world_ = glm::mat4(1.0f);
};

/**
 * @brief Applies chamfer editing operations to the active mesh.
 */
class OP final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the chamfer editing operation from the supplied parameters.
     * @param mesh Surface mesh borrowed for the operation.
     */
    explicit OP(const Mesh* mesh);

    /**
     * @brief Tests whether the operation is selected.
     * @param edge Edge to process.
     * @return True when the input is selected.
     */
    bool IsSelected(const Edge* edge) const;

    /**
     * @brief Checks for selected edges.
     * @return True if selected edges is available.
     */
    bool HasSelectedEdges() const;

    /**
     * @brief Adds the selected edge.
     * @param edge Edge to process.
     */
    void AddSelectedEdge(const Edge* edge);

    /**
     * @brief Discards the current contents.
     */
    void Clear();

    /**
     * @brief Creates a bevel along the selected geometry.
     * @param options Settings for this operation.
     * @return Shared ownership of the resulting mesh.
     */
    std::shared_ptr<Mesh> Bevel(const BevelOptions* options) const;

private:

    /**
     * @brief Surface mesh used by the current operation.
     */
    const Mesh* mesh_ = nullptr;

    /**
     * @brief Selected edges in storage order.
     */
    std::vector<Edge> selected_edges_;

    /**
     * @brief Selected edges mask.
     */
    XOS::TS::Base::SparseMask selected_edges_mask_;
};

/**
 * @brief Applies the bevel edges operation to the current selection.
 * @param mesh Surface mesh borrowed for the operation.
 * @param selectedEdges Edges selected for the edit.
 * @param options Settings for this operation.
 * @return Shared ownership of the resulting mesh.
 */
std::shared_ptr<Mesh>
BevelEdges(const Mesh* mesh, std::span<const Edge> selectedEdges, const BevelOptions* options);

}

#endif
