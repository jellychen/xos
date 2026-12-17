/**
 * @file cylinder.cc
 * @brief Cylinder for halfedge mesh.
 */

#include "cylinder.h"

#include "surface/embedded/shapes.h"

namespace XOS::TS::Surface::Chamfer::RoundShapes {

/**
 * @brief Initializes the cylinder from the supplied parameters.
 * @param nSubdivison N subdivison.
 * @param r Radius in model units.
 * @param h Height or step length.
 * @throws std::invalid_argument Arguments error.
 */
Cylinder::Cylinder(size_t nSubdivison, float r, float h) {
    if (nSubdivison < 3 || r <= 0 || h <= 0) {
        throw std::invalid_argument("arguments error");
    }
    mesh_        = Shapes::Cylinder(nSubdivison, r, h);
    auto faces   = mesh_->FacesCount();
    top_face_    = Face(faces - 1);
    bottom_face_ = Face(faces - 2);
}

/**
 * @brief Creates a bevel along the selected geometry.
 * @param offset Displacement or starting offset.
 * @return True if the requested operation succeeds.
 */
bool Cylinder::Bevel(float offset) {
    if (offset <= 0) {
        return false;
    }

    try {
        if (!chamfer_e_isolate_) {
            chamfer_e_isolate_ = std::make_unique<Chamfer::E::Isolate>(mesh_);
            for (const auto& h : mesh_->Halfedges(top_face_)) {
                chamfer_e_isolate_->AddSelectedEdge(h);
            }

            for (const auto& h : mesh_->Halfedges(bottom_face_)) {
                chamfer_e_isolate_->AddSelectedEdge(h);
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
bool Cylinder::FilletRoundCorner(size_t segmentsCount) {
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
std::shared_ptr<Mesh> Cylinder::GetMesh() const {
    if (!chamfer_e_isolate_) {
        return mesh_;
    }

    return chamfer_e_isolate_->GetMesh();
}

}
