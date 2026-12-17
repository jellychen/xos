/**
 * @file op-vertex-normal-offset.cc
 * @brief Op vertex normal offset for halfedge mesh.
 */

#include "op.h"

#include "op-vertex-normal-offset-context.h"
#include "surface/algorithms/intersections.h"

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
 * @return False for malformed input, nonfinite travel, collapse or intersection.
 */
bool OP::VertexNormalOffset(float offset, std::shared_ptr<OPVertexNormalOffsetContext> context) {
    if (!mesh_ || !std::isfinite(offset) || (context && context->related_mesh_ != mesh_) ||
        !mesh_->IsManifoldSurface()) {
        return false;
    }
    auto candidate = mesh_->MakeSnapshot();
    candidate->MakeEffectiveFacesVerticesNormal();
    const auto normals = candidate->GetVertexProperty<Normal>("v:normal");
    std::vector<OPVertexNormalOffsetContext::V> changes;
    if (context) {
        changes.reserve(mesh_->VerticesCount());
    }

    /*
     * Preserve the original pre-displacement normals for absolute drag updates.
     */
    for (auto vertex : mesh_->Vertices()) {
        const auto p = ToGLM(mesh_->GetPosition(vertex));
        const auto n = ToGLM(normals[vertex]);
        if (context) {
            OPVertexNormalOffsetContext::V entry;
            entry.vertex_ = vertex;
            entry.start_  = p;
            entry.dir_    = n;
            changes.push_back(entry);
        }
        if (!Base::IsZero(offset)) {
            const auto moved = n * offset + p;
            candidate->SetPosition(vertex, Point(moved.x, moved.y, moved.z));
        }
    }

    if (!IsManifoldWithoutIntersections(*candidate)) {
        return false;
    }
    *mesh_ = *candidate;
    if (context) {
        context->offset_  = offset;
        context->vs_      = std::move(changes);
        context->version_ = std::move(candidate);
    }
    return true;
}

}
