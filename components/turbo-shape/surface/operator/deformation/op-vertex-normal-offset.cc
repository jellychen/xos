/**
 * @file op-vertex-normal-offset.cc
 * @brief Op vertex normal offset for halfedge mesh.
 */

#include "op.h"

#include "op-vertex-normal-offset-context.h"
#include "position-edit.h"

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief Applies the vertex normal offset operation to the current selection.
 * @param offset Displacement or starting offset.
 * @return True if the requested operation succeeds.
 */
bool OP::VertexNormalOffset(float offset) {
    return !Base::IsZero(offset) && VertexNormalOffset(offset, nullptr);
}

/**
 * @brief Computes normals and positions on a private version before publishing either column.
 * @param offset Signed travel along the vertex normal in model units.
 * @param context Optional drag state bound to this mesh, replaced only after success.
 * @return False for invalid input or nonfinite travel.
 */
bool OP::VertexNormalOffset(float offset, std::shared_ptr<OPVertexNormalOffsetContext> context) {
    if (!mesh_ || !std::isfinite(offset) || (context && context->related_mesh_ != mesh_)) {
        return false;
    }
    Mesh work(*mesh_);
    work.MakeEffectiveFacesVerticesNormal();
    const auto normals    = work.GetVertexProperty<Normal>("v:normal");
    const bool stationary = Base::IsZero(offset);
    const bool applied    = work.MapPositions([&](Vertex v, const glm::vec3& p) {
        return stationary ? p : ToGLM(normals[v]) * offset + p;
    });
    if (!applied) {
        return false;
    }

    /*
     * Store only live handles, in their original order, after the full edit
     * has passed. The retained normals are those before displacement.
     */
    std::vector<OPVertexNormalOffsetContext::V> changes;
    if (context) {
        changes.reserve(mesh_->VerticesCount());
        for (auto v : mesh_->Vertices()) {
            changes.push_back({v, ToGLM(mesh_->GetPosition(v)), ToGLM(normals[v])});
        }
    }
    mesh_->SwapState(work);
    if (context) {
        context->offset_ = offset;
        context->vs_     = std::move(changes);
        context->drag_.Bind(*mesh_, context->vs_);
    }
    return true;
}

}
