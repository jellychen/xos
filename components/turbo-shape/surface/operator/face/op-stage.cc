/**
 * @file op-stage.cc
 * @brief Builds all walls on a private version before publishing any face displacement.
 */

#include "op.h"

#include "op-extrude-context.h"
#include "op-haulout-context.h"
#include "base/containers/sparse-mask.h"

#include <type_traits>

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Stages a batch of individual faces or connected regions as a single edit.
 * @param faces Borrowed source selection.
 * @param count Number of face handles.
 * @param separately Give each selected face its own side walls.
 * @param context Destination session bound to this mesh.
 * @param region Optional explicit region, checked against the target mesh.
 * @return False without replacing any mesh or session data on failure.
 */
template <class Context>
bool OP::StageOffset(
    const Face*                      faces,
    size_t                           count,
    bool                             separately,
    const std::shared_ptr<Context>&  context,
    const MeshConnectedFacesCluster* region) {
    if (!mesh_ || !faces || !count || !context || context->related_mesh_ != mesh_ ||
        (context->expected_ && !mesh_->SharesStateWith(*context->expected_))) {
        return false;
    }

    /*
     * Reject missing or deleted faces before creating any property slots.
     * Multiple occurrences of the same selected face count as one request.
     */
    Base::SparseMask selected(false);
    for (size_t i = 0; i < count; ++i) {
        if (!mesh_->Available(faces[i])) {
            return false;
        }
        selected.Set(faces[i].Index(), true);
    }
    if (region) {
        if (region->Borders().empty()) {
            return false;
        }
        for (const auto side : region->Borders()) {
            if (!mesh_->Available(side) || mesh_->IsBoundary(side) ||
                !selected.Get(mesh_->GetFace(side).Index())) {
                return false;
            }
            const auto opposite = mesh_->OppositeHalfedge(side);
            if (!mesh_->IsBoundary(opposite) && selected.Get(mesh_->GetFace(opposite).Index())) {
                return false;
            }
        }
    }

    /*
     * Build into a temporary session so a failure in the last component also
     * discards displacement handles from all earlier components.
     */
    auto    work = mesh_->MakeSnapshot();
    OP      editor(work, matrix_);
    Context staged(work);
    if (separately) {
        MeshConnectedFacesCluster single;
        for (size_t i = 0; i < count; ++i) {
            const auto face = faces[i];
            if (!selected.Get(face.Index())) {
                continue;
            }
            selected.Set(face.Index(), false);
            single.Clear();
            single.AddFace(face);
            if constexpr (std::is_same_v<Context, OPExtrudeContext>) {
                single.AddBorder(work->GetHalfedge(face));
            } else {
                for (const auto side : work->Halfedges(face)) {
                    single.AddBorder(side);
                }
            }
            if (!editor.BuildOffset(single, staged)) {
                return false;
            }
        }
    } else {
        const auto regions = MeshConnectedFacesCluster::Divide(work.get(), faces, count);
        if (regions.empty() || (region && regions.size() != 1)) {
            return false;
        }
        for (const auto& cluster : regions) {
            if (!editor.BuildOffset(cluster, staged)) {
                return false;
            }
        }
    }
    auto expected      = mesh_->MakeSnapshot();
    context->vs_       = std::move(staged.vs_);
    context->pending_  = std::move(work);
    context->expected_ = std::move(expected);
    context->offset_   = 0.0f;
    return true;
}

/**
 * @brief Stages the extrude separately operation until SetOffset provides a valid displacement.
 * @param faces Faces participating in the operation.
 * @param count Number of entries to process.
 * @param context Shared operation extrude context handle.
 * @return True if the requested operation succeeds.
 */
bool OP::ExtrudeSeparately(
    const Face*                       faces,
    size_t                            count,
    std::shared_ptr<OPExtrudeContext> context) {
    return StageOffset(faces, count, true, context);
}

/**
 * @brief Stages the extrude operation until SetOffset provides a valid displacement.
 * @param faces Faces participating in the operation.
 * @param count Number of entries to process.
 * @param context Shared operation extrude context handle.
 * @return True if the requested operation succeeds.
 */
bool OP::Extrude(const Face* faces, size_t count, std::shared_ptr<OPExtrudeContext> context) {
    return StageOffset(faces, count, false, context);
}

/**
 * @brief Stages the extrude operation until SetOffset provides a valid displacement.
 * @param cluster Cluster.
 * @param context Shared operation extrude context handle.
 * @return True if the requested operation succeeds.
 */
bool OP::Extrude(
    const MeshConnectedFacesCluster&  cluster,
    std::shared_ptr<OPExtrudeContext> context) {
    return StageOffset(cluster.Faces().data(), cluster.Faces().size(), false, context, &cluster);
}

/**
 * @brief Stages the haulout operation until SetOffset provides a valid displacement.
 * @param cluster Cluster.
 * @param context Shared operation haulout context handle.
 * @return True if the requested operation succeeds.
 */
bool OP::Haulout(
    const MeshConnectedFacesCluster&  cluster,
    std::shared_ptr<OPHauloutContext> context) {
    return StageOffset(cluster.Faces().data(), cluster.Faces().size(), false, context, &cluster);
}

/**
 * @brief Stages the haulout operation until SetOffset provides a valid displacement.
 * @param faces Faces participating in the operation.
 * @param count Number of entries to process.
 * @param separately Flag controlling separately.
 * @param context Shared operation haulout context handle.
 * @return True if the requested operation succeeds.
 */
bool OP::Haulout(
    const Face*                       faces,
    size_t                            count,
    bool                              separately,
    std::shared_ptr<OPHauloutContext> context) {
    return StageOffset(faces, count, separately, context);
}

}
