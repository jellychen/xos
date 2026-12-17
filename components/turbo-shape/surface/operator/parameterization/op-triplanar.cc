/**
 * @file op-triplanar.cc
 * @brief Op triplanar for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::ParameterizationOps {

/**
 * @brief Retrieves the triplanar of the parameterization editing operation.
 * @return True if the requested operation succeeds.
 */
bool OP::Triplanar() {
    assert(mesh_);
    if (mesh_->IsEmpty()) {
        return false;
    }

    auto        box          = Bounds(*(mesh_.get()));
    const auto& minimumValue = box.GetMin();
    const auto& max          = box.GetMax();
    auto        xLen         = max.x - minimumValue.x;
    auto        yLen         = max.y - minimumValue.y;
    auto        zLen         = max.z - minimumValue.z;
    auto        normalized   = [](float value, float min, float length) {
        return XOS::TS::Base::IsZero(length) ? 0.0f : (value - min) / length;
    };

    auto vNormal = mesh_->EnsureVertexProperty<Normal>("v:normal");
    mesh_->MakeEffectiveFacesVerticesNormal();

    auto tex = mesh_->EnsureVertexProperty<TexCoord>("v:tex");
    for (const auto& v : mesh_->Vertices()) {
        if (!mesh_->IsValid(v) || mesh_->IsDeleted(v)) {
            continue;
        }

        auto position = ToGLM(mesh_->GetPosition(v));

        auto n    = ToGLM(vNormal[v]);
        auto absN = glm::abs(n);

        /*
         * UV.
         */
        glm::vec2 uv = {0, 0};

        if (absN.x >= absN.y && absN.x >= absN.z) {
            uv.x = normalized(position.z, minimumValue.z, zLen);
            uv.y = normalized(position.y, minimumValue.y, yLen);
        } else if (absN.y >= absN.x && absN.y >= absN.z) {
            uv.x = normalized(position.x, minimumValue.x, xLen);
            uv.y = normalized(position.z, minimumValue.z, zLen);
        } else {
            uv.x = normalized(position.x, minimumValue.x, xLen);
            uv.y = normalized(position.y, minimumValue.y, yLen);
        }

        tex(v, true) = TexCoord(uv.x, uv.y);
    }

    return true;
}

}
