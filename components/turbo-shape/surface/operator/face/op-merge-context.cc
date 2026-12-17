/**
 * @file op-merge-context.cc
 * @brief Op merge context for halfedge mesh.
 */

#include "op-merge-context.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Retains shared ownership of the mesh for the lifetime of this operation merge context.
 * @param mesh Shared mesh handle.
 * @throws std::invalid_argument Mesh is required.
 */
OPMergeContext::OPMergeContext(std::shared_ptr<Mesh> mesh) {
    if (!mesh) {
        throw std::invalid_argument("mesh is required");
    }
    related_mesh_ = std::move(mesh);
}

/**
 * @brief Provides the faces in storage or incident order.
 * @return Range borrowing the stored faces.
 */
const std::vector<Face>& OPMergeContext::Faces() const {
    return faces_;
}

/**
 * @brief Discards the current contents.
 */
void OPMergeContext::Clear() {
    faces_.clear();
}

}
