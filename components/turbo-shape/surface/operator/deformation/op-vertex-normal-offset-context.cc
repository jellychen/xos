/**
 * @file op-vertex-normal-offset-context.cc
 * @brief Op vertex normal offset context for halfedge mesh.
 */

#include "op-vertex-normal-offset-context.h"

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief Retains shared ownership of the mesh for the lifetime of this operation vertex normal
 * offset context.
 * @param mesh Shared mesh handle.
 * @throws std::invalid_argument Mesh is required.
 */
OPVertexNormalOffsetContext::OPVertexNormalOffsetContext(std::shared_ptr<Mesh> mesh) {
    if (!mesh) {
        throw std::invalid_argument("mesh is required");
    }
    related_mesh_ = std::move(mesh);
}

/**
 * @brief Returns the current displacement.
 * @return Offset.
 */
float OPVertexNormalOffsetContext::Offset() const {
    return offset_;
}

/**
 * @brief Replays the normal displacement from the captured input.
 * @param offset Signed displacement along the captured vertex normal.
 */
void OPVertexNormalOffsetContext::SetOffset(float offset) {
    drag_.Update(*related_mesh_, vs_, offset, offset_, [](const V& entry, float value) {
        return entry.start_ + entry.dir_ * value;
    });
}

}
