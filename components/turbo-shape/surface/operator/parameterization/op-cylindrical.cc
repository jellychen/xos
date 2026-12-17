/**
 * @file op-cylindrical.cc
 * @brief Op cylindrical for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::ParameterizationOps {

/**
 * @brief Retrieves the cylindrical of the parameterization editing operation.
 * @return True if the requested operation succeeds.
 */
bool OP::Cylindrical() {
    assert(mesh_);

    if (mesh_->IsEmpty()) {
        return false;
    }
    const auto  box    = Bounds(*mesh_);
    const auto& min    = box.GetMin();
    const auto& max    = box.GetMax();
    float       zMax   = max.z;
    float       zMin   = min.z;
    const float height = zMax - zMin;

    auto tex = mesh_->EnsureVertexProperty<TexCoord>("v:tex");
    for (const auto& v : mesh_->Vertices()) {
        if (!mesh_->IsValid(v) || mesh_->IsDeleted(v)) {
            continue;
        }

        auto position = ToGLM(mesh_->GetPosition(v));

        glm::vec2 uv = {0, 0};
        uv.x         = (std::atan2(position.y, position.x) / (2.0 * std::numbers::pi)) + 0.5f;
        /*
         * A planar sheet has no axial span. Keep its coordinates at the
         * middle of the texture instead of producing a division by zero.
         */
        uv.y = height > 0 ? (position.z - zMin) / height : 0.5f;

        tex(v, true) = TexCoord(uv.x, uv.y);
    }

    return true;
}

}
