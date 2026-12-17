/**
 * @file op.cc
 * @brief Op for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::ParameterizationOps {

/**
 * @brief Retains shared ownership of the mesh for the lifetime of this parameterization editing
 * operation.
 * @param mesh Shared mesh handle passed by reference.
 * @throws std::invalid_argument Nullptr == mesh_.
 */
OP::OP(std::shared_ptr<Mesh>& mesh) : mesh_(mesh) {
    if (nullptr == mesh_) {
        throw std::invalid_argument("nullptr == mesh_");
    }
}

}
