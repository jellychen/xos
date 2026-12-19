/**
 * @file op-stage.cc
 * @brief Links selected side walls and records the vertices moved by subsequent drags.
 */

#include "op.h"

#include "surface/scoped-recycler.h"
#include "op-extrude-context.h"
#include "op-haulout-context.h"
#include "base/containers/sparse-mask.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Connects the walls of individual faces or connected regions in selection order.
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
    if (!mesh_ || !faces || !count || !context || context->related_mesh_ != mesh_) {
        return false;
    }
    Base::SparseMask selected(false);
    for (size_t i = 0; i < count; ++i) {
        if (!mesh_->Available(faces[i])) {
            return false;
        }
        if (separately || region) {
            selected.Set(faces[i].Index(), true);
        }
    }
    if (region) {
        if (region->Borders().empty()) {
            return false;
        }
        for (auto side : region->Borders()) {
            if (!mesh_->Available(side) || mesh_->IsBoundary(side) ||
                !selected.Get(mesh_->GetFace(side).Index())) {
                return false;
            }
            const auto other = mesh_->OppositeHalfedge(side);
            if (!mesh_->IsBoundary(other) && selected.Get(mesh_->GetFace(other).Index())) {
                return false;
            }
        }
    }

    /*
     * Resolve all rims before inserting the first wall. A complete closed
     * component has no contour to displace and cannot start this operation.
     */
    const Surface::Detail::ScopedRecycler scope;
    Context                               records(mesh_);
    if (count == 1) {
        MeshConnectedFacesCluster single;
        single.AddFace(faces[0]);
        auto seed = mesh_->GetHalfedge(faces[0]);
        for (const auto side : mesh_->Halfedges(faces[0])) {
            seed = std::min(seed, side);
        }
        single.AddBorder(seed);
        if (!BuildOffset(single, records)) {
            return false;
        }
    } else if (separately) {
        MeshConnectedFacesCluster single;
        for (size_t i = 0; i < count; ++i) {
            const auto face = faces[i];
            if (!selected.Get(face.Index())) {
                continue;
            }
            selected.Set(face.Index(), false);
            single.Clear();
            single.AddFace(face);
            single.AddBorder(mesh_->GetHalfedge(face));
            if (!BuildOffset(single, records)) {
                return false;
            }
        }
    } else {
        const auto regions = MeshConnectedFacesCluster::Divide(mesh_.get(), faces, count);
        if (regions.empty() || (region && regions.size() != 1)) {
            return false;
        }
        for (const auto& cluster : regions) {
            if (cluster.Borders().empty()) {
                return false;
            }
        }
        for (const auto& cluster : regions) {
            if (!BuildOffset(cluster, records)) {
                return false;
            }
        }
    }
    context->vs_           = std::move(records.vs_);
    context->vertex_slots_ = mesh_->VerticesSize();
    context->offset_       = 0.0f;
    return true;
}

/**
 * @brief Builds separate walls around each selected face.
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
 * @brief Builds extrusion walls at the starting positions.
 * @param faces Faces participating in the operation.
 * @param count Number of entries to process.
 * @param context Shared operation extrude context handle.
 * @return True if the requested operation succeeds.
 */
bool OP::Extrude(const Face* faces, size_t count, std::shared_ptr<OPExtrudeContext> context) {
    return StageOffset(faces, count, false, context);
}

/**
 * @brief Builds extrusion walls at the starting positions.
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
 * @brief Builds inset walls at the starting positions.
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
 * @brief Builds inset walls at the starting positions.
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
