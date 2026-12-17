/**
 * @file pyramid.cc
 * @brief Pyramid for halfedge mesh.
 */

#include "pyramid.h"

namespace XOS::TS::Surface::Chamfer::RoundShapes {

/**
 * @brief Initializes the pyramid with its default state.
 */
Pyramid::Pyramid() {
    mesh_ = std::make_shared<Mesh>();

    /*
     * Height in model units.
     */
    auto h = 1.f;

    /*
     * Base edge length.
     */
    auto sideLen = 1.f;

    /*
     * Half the base edge length.
     */
    auto halfSideLen = sideLen / 2.f;
    auto half        = halfSideLen;

    auto v0 = mesh_->AddVertex(-half, +half, 0);
    auto v1 = mesh_->AddVertex(-half, -half, 0);
    auto v2 = mesh_->AddVertex(+half, -half, 0);
    auto v3 = mesh_->AddVertex(+half, +half, 0);
    auto v4 = mesh_->AddVertex(0, 0, h);

    mesh_->AddTriangle(v1, v2, v4);
    mesh_->AddTriangle(v2, v3, v4);
    mesh_->AddTriangle(v3, v0, v4);
    mesh_->AddTriangle(v0, v1, v4);

    mesh_->AddQuad(v0, v3, v2, v1);
}

/**
 * @brief Creates a bevel along the selected geometry.
 * @param offset Displacement or starting offset.
 * @return True if the requested operation succeeds.
 */
bool Pyramid::Bevel(float offset) {
    if (offset <= 0) {
        return false;
    }

    try {
        if (!chamfer_e_isolate_) {
            chamfer_e_isolate_ = std::make_unique<Chamfer::E::Isolate>(mesh_);
            for (const auto& e : mesh_->Edges()) {
                chamfer_e_isolate_->AddSelectedEdge(e);
            }
        }

        return chamfer_e_isolate_->Bevel(offset);
    } catch (...) {
    }

    return false;
}

/**
 * @brief Rounds the junction of consecutive segments with a fillet.
 * @param segmentsCount Number of segments along the generated profile.
 * @return True if the requested operation succeeds.
 */
bool Pyramid::FilletRoundCorner(size_t segmentsCount) {
    if (segmentsCount <= 1 || !chamfer_e_isolate_) {
        return false;
    }

    try {
        return chamfer_e_isolate_->FilletRoundCorner(segmentsCount);
    } catch (...) {
    }

    return false;
}

/**
 * @brief Returns the mesh associated with this operation.
 * @return Shared ownership of the resulting mesh.
 */
std::shared_ptr<Mesh> Pyramid::GetMesh() const {
    if (!chamfer_e_isolate_) {
        return mesh_;
    }

    return chamfer_e_isolate_->GetMesh();
}

}
