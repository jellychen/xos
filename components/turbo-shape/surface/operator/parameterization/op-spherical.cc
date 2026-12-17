/**
 * @file op-spherical.cc
 * @brief Op spherical for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::ParameterizationOps {

/**
 * @brief Retrieves the spherical of the parameterization editing operation.
 * @return True if the requested operation succeeds.
 */
bool OP::Spherical() {
    assert(mesh_);
    if (mesh_->IsEmpty()) {
        return false;
    }

    auto box = Bounds(*(mesh_.get()));

    auto center = box.GetCenter();

    auto tex = mesh_->EnsureVertexProperty<TexCoord>("v:tex");
    for (const auto& v : mesh_->Vertices()) {
        if (!mesh_->IsValid(v) || mesh_->IsDeleted(v)) {
            continue;
        }
        auto position  = ToGLM(mesh_->GetPosition(v));
        auto direction = position - center;
        auto length    = glm::length(direction);
        if (XOS::TS::Base::IsZero(length)) {
            tex(v, true) = TexCoord(0.5f, 0.5f);
            continue;
        }

        auto  d      = direction / length;
        float x      = std::atan2(d.z, d.x) / (2.0 * std::numbers::pi) + 0.5f;
        float y      = std::asin(std::clamp(d.y, -1.0f, 1.0f)) / std::numbers::pi + 0.5f;
        tex(v, true) = TexCoord(x, y);
    }

    return true;
}

}
