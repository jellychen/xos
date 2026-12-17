/**
 * @file solid-model.cc
 * @brief Solid model for halfedge mesh.
 */

#include "solid-model.h"

namespace XOS::TS::Surface {

/**
 * @brief Builds the solid model from the current inputs.
 * @param decl Decl.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<Mesh> SolidModel::Build(const Decl& decl) {
    if (!decl.vb_ || 0 == decl.vb_count_ || !decl.fb_ || 0 == decl.fb_count_ || !decl.fv_ ||
        0 == decl.fv_count_) {
        return {};
    }

    auto mesh = std::make_shared<Mesh>();

    for (int i = 0; i < decl.vb_count_ / 3; ++i) {
        auto x = decl.vb_[i * 3];
        auto y = decl.vb_[i * 3 + 1];
        auto z = decl.vb_[i * 3 + 2];
        mesh->AddVertex(x, y, z);
    }

    std::vector<Vertex> vertices;
    size_t              offset = 0;
    for (size_t i = 0; i < decl.fv_count_; ++i) {
        auto count = decl.fv_[i];
        for (int j = 0; j < count; ++j) {
            vertices.emplace_back(Vertex(decl.fb_[offset + j]));
        }
        offset += count;

        if (vertices.size() >= 3) {
            mesh->AddFace(vertices);
        }
        vertices.clear();
    }

    return mesh;
}

}
