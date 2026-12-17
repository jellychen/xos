/**
 * @file op-mem-usage-rate.cc
 * @brief Op mem usage rate for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::MiscOps {

/**
 * @brief Retrieves the mem usage rate of the misc editing operation.
 * @return Mem usage rate.
 * @throws std::runtime_error Mesh is invalidate.
 */
float OP::MemUsageRate() const {
    if (!mesh_) {
        throw std::runtime_error("mesh is invalidate");
    }

    /*
     * Calculate the memory usage of the mesh.
     */
    auto a = mesh_->VerticesCount() + mesh_->EdgesCount() + mesh_->HalfedgesCount() +
             mesh_->FacesCount();

    /*
     * Calculate the total size of the mesh.
     */
    auto b =
        mesh_->VerticesSize() + mesh_->EdgesSize() + mesh_->HalfedgesSize() + mesh_->FacesSize();

    if (0 == b) {
        return 1.0;

        /*
         * Otherwise, return the memory usage rate.
         */
    } else {
        return (float)a / (float)b;
    }
}

}
