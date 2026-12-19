/**
 * @file op-cylindrical.cc
 * @brief Op cylindrical for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::ParameterizationOps {

/**
 * @brief Maps each live vertex to its azimuth and normalized axial height.
 * @return True if the requested operation succeeds.
 */
bool OP::Cylindrical() {
    if (!mesh_ || mesh_->IsEmpty()) {
        return false;
    }

    /*
     * Projection uses only the axial range. The vertex iterator already skips tombstones.
     */
    float zMin = mesh_->GetPosition(*mesh_->VerticesBegin())[2], zMax = zMin;
    for (const auto vertex : mesh_->Vertices()) {
        const float z = mesh_->GetPosition(vertex)[2];
        zMin          = std::min(zMin, z);
        zMax          = std::max(zMax, z);
    }
    const float height = zMax - zMin;

    auto tex = mesh_->EnsureVertexProperty<TexCoord>("v:tex");
    for (const auto& v : mesh_->Vertices()) {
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
