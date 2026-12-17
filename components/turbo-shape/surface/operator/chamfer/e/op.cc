/**
 * @file op.cc
 * @brief Op for halfedge mesh.
 */

#include "op.h"

#include "bevel-session.h"
#include "topology-snapshot.h"

namespace XOS::TS::Surface::Chamfer::E {

/**
 * @brief Initializes the chamfer editing operation from the supplied parameters.
 * @param mesh Surface mesh borrowed for the operation.
 * @throws std::invalid_argument Chamfer::E::OP mesh is null.
 */
OP::OP(const Mesh* mesh)
    : mesh_(mesh), selected_edges_mask_(false, mesh ? mesh->EdgesSize() + 1 : 1) {
    if (nullptr == mesh_) {
        throw std::invalid_argument("Chamfer::E::OP mesh is null");
    }
}

/**
 * @brief Tests whether the operation is selected.
 * @param edge Edge to process.
 * @return True when the input is selected.
 */
bool OP::IsSelected(const Edge* edge) const {
    if (nullptr == mesh_ || nullptr == edge || !mesh_->Available(*edge)) {
        return false;
    }

    return selected_edges_mask_.Get(edge->Index());
}

/**
 * @brief Checks for selected edges.
 * @return True if selected edges is available.
 */
bool OP::HasSelectedEdges() const {
    return !selected_edges_.empty();
}

/**
 * @brief Adds the selected edge.
 * @param edge Edge to process.
 */
void OP::AddSelectedEdge(const Edge* edge) {
    if (nullptr == mesh_ || nullptr == edge || !IsValidBevelEdge(mesh_, edge)) {
        return;
    }
    if (selected_edges_mask_.Get(edge->Index())) {
        return;
    }
    selected_edges_mask_.Set(edge->Index(), true);
    selected_edges_.emplace_back(*edge);
}

/**
 * @brief Discards the current contents.
 */
void OP::Clear() {
    selected_edges_.clear();
    selected_edges_mask_.Reset(false);
}

/**
 * @brief Creates a bevel along the selected geometry.
 * @param options Settings for this operation.
 * @return Shared ownership of the resulting mesh.
 */
std::shared_ptr<Mesh> OP::Bevel(const BevelOptions* options) const {
    return BevelEdges(mesh_, selected_edges_, options);
}

/**
 * @brief Applies the bevel edges operation to the current selection.
 * @param mesh Surface mesh borrowed for the operation.
 * @param selectedEdges Edges selected for the edit.
 * @param options Settings for this operation.
 * @return Shared ownership of the resulting mesh.
 */
std::shared_ptr<Mesh>
BevelEdges(const Mesh* mesh, std::span<const Edge> selectedEdges, const BevelOptions* options) {
    BevelSession session;
    return session.Run(mesh, selectedEdges, options);
}

}
