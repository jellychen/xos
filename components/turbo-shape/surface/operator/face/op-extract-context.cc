/**
 * @file op-extract-context.cc
 * @brief Op extract context for halfedge mesh.
 */

#include "op-extract-context.h"

#include <cmath>

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Retains shared ownership of the mesh for the lifetime of this operation extract context.
 * @param mesh Shared mesh handle.
 * @throws std::invalid_argument Mesh is required.
 */
OPExtractContext::OPExtractContext(std::shared_ptr<Mesh> mesh) {
    if (!mesh) {
        throw std::invalid_argument("mesh is required");
    }
    related_mesh_ = std::move(mesh);
}

/**
 * @brief Provides the faces in selection order.
 * @return Borrowed handles on the newly created patch.
 */
const std::vector<Face>& OPExtractContext::Faces() const {
    return faces_;
}

/**
 * @brief Separates the extracted patch using a finite, nonzero displacement.
 * @param offset Displacement of the extracted patch in model units.
 * @return True if the complete edited surface has been committed.
 */
bool OPExtractContext::SetOffset(const Point& offset) {
    if (starts_.empty() || first_vertex_ + starts_.size() != related_mesh_->VerticesSize() ||
        ToGLM(offset) == glm::vec3(0) || !std::isfinite(offset[0]) || !std::isfinite(offset[1]) ||
        !std::isfinite(offset[2])) {
        return false;
    }
    for (size_t i = 0; i < starts_.size(); ++i) {
        related_mesh_->SetPosition(Vertex(first_vertex_ + i), starts_[i] + offset);
    }
    return true;
}

}
