/**
 * @file icosahedron.cc
 * @brief Icosahedron for halfedge mesh.
 */

#include "icosahedron.h"

namespace XOS::TS::Surface::Chamfer::RoundShapes {

/**
 * @brief Initializes the icosahedron with its default state.
 */
Icosahedron::Icosahedron() {
    mesh_ = Shapes::Icosahedron();
}

/**
 * @brief Creates a bevel along the selected geometry.
 * @param offset Displacement or starting offset.
 * @return True if the requested operation succeeds.
 */
bool Icosahedron::Bevel(float offset) {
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
bool Icosahedron::FilletRoundCorner(size_t segmentsCount) {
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
std::shared_ptr<Mesh> Icosahedron::GetMesh() const {
    if (!chamfer_e_isolate_) {
        return mesh_;
    }

    return chamfer_e_isolate_->GetMesh();
}

}
