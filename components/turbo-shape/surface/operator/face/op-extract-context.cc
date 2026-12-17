/**
 * @file op-extract-context.cc
 * @brief Op extract context for halfedge mesh.
 */

#include "op-extract-context.h"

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
 * @brief Provides the faces in storage or incident order.
 * @return Range borrowing the stored faces.
 */
const std::vector<Face>& OPExtractContext::Faces() const {
    return faces_;
}

}
