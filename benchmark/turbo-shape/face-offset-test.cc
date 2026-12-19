/**
 * @file face-offset-test.cc
 * @brief Verifies immediate face walls, rejected drags and complete branch restoration.
 */

#include "surface-state.h"
#include "surface-topology.h"

#include <surface/embedded/shapes.h>
#include <surface/operator/face/op.h>
#include <surface/operator/face/op-extrude-context.h>
#include <surface/operator/face/op-haulout-context.h>

#include <limits>
#include <type_traits>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;

/**
 * @brief Tests one or more selected cube faces across two previews and an external undo.
 * @tparam Context Either the extrusion or the inset session.
 * @param separately Process adjacent faces individually.
 * @param useCluster Supply a precomputed connected region.
 */
template <class Context>
void CheckEdit(bool separately, bool useCluster) {
    auto root = Shapes::Hexahedron();
    LabelSurface(*root, 19);
    auto        mesh        = root->MakeSnapshot();
    const auto  saved       = SurfaceState(*root);
    const Face  selection[] = {Face(0), Face(1), Face(0)};
    const Face  invalid[]   = {Face(0), Face()};
    FaceOps::OP edit(mesh);
    const auto  session = std::make_shared<Context>(mesh);
    const auto  foreign = std::make_shared<Context>(root);

    /*
     * All entry points must reject an invalid handle or a session owned by a
     * different mesh, including a snapshot that shares every property page.
     */
    const auto stage =
        [&](const Face* faces, size_t count, const std::shared_ptr<Context>& context) {
            if constexpr (std::is_same_v<Context, FaceOps::OPExtrudeContext>) {
                return separately ? edit.ExtrudeSeparately(faces, count, context)
                                  : edit.Extrude(faces, count, context);
            } else {
                return edit.Inset(faces, count, separately, context);
            }
        };
    RequireSurface(
        !stage(invalid, 2, session) && !stage(selection, 1, foreign) &&
            !stage(selection, 1, nullptr) && session->Empty() && mesh->SharesStateWith(*root),
        "Rejected selection modified a face session");
    if (useCluster) {
        const auto regions = MeshConnectedFacesCluster::Divide(mesh.get(), selection, 1);
        RequireSurface(regions.size() == 1, "Missing test region");
        if constexpr (std::is_same_v<Context, FaceOps::OPExtrudeContext>) {
            RequireSurface(edit.Extrude(regions.front(), session), "Cluster extrusion rejected");
        } else {
            RequireSurface(edit.Haulout(regions.front(), session), "Cluster haulout rejected");
        }
    } else {
        RequireSurface(stage(selection, 3, session), "Unable to stage adjacent faces");
    }
    RequireSurface(
        !session->Empty() && mesh->IsManifoldTopology(true) &&
            mesh->FacesCount() == root->FacesCount() + (useCluster   ? 4
                                                        : separately ? 8
                                                                     : 6) &&
            SurfaceState(*root) == saved,
        "Initial walls must form a closed manifold without changing the source");
    const auto walls = SurfaceState(*mesh);

    /*
     * Invalid offsets must preserve the new walls and the current offset.
     */
    RequireSurface(
        !session->SetOffset(0) && !session->SetOffset(std::numeric_limits<float>::infinity()) &&
            !session->SetOffset(std::numeric_limits<float>::quiet_NaN()) &&
            session->Offset() == 0 && SurfaceState(*mesh) == walls,
        "Invalid displacement changed the original state");
    RequireSurface(
        session->SetOffset(0.03125f) && mesh->IsManifoldSurface(true),
        "First displacement did not produce a closed manifold");
    CheckTopology(*mesh, 0, 2);
    const auto retained = mesh->MakeSnapshot();
    const auto first    = SurfaceState(*mesh);
    RequireSurface(
        first != saved && !session->SetOffset(0) && session->Offset() == 0.03125f &&
            SurfaceState(*mesh) == first,
        "Collapsed preview replaced the previous valid version");
    RequireSurface(
        session->SetOffset(0.0625f) && mesh->IsManifoldSurface(true), "Second preview failed");
    auto       redo   = mesh->MakeSnapshot();
    const auto second = SurfaceState(*redo);
    RequireSurface(
        first != second && SurfaceState(*root) == saved && SurfaceState(*retained) == first,
        "Preview changed a retained version");
    *mesh = *root;
    RequireSurface(
        !session->SetOffset(0.125f) && SurfaceState(*mesh) == saved,
        "An old face session survived an external rollback");
    *mesh = *redo;
    RequireSurface(
        SurfaceState(*mesh) == second && SurfaceState(*root) == saved,
        "Face transaction lost topology or attributes after redo");
}

}

/**
 * @brief Exercises both face tools, connected and separate selection, and stale edits.
 * @return Zero if every accepted preview is closed and every rejected edit is atomic.
 */
int main() {
    for (bool separate : {false, true}) {
        CheckEdit<FaceOps::OPExtrudeContext>(separate, false);
        CheckEdit<FaceOps::OPHauloutContext>(separate, false);
    }
    CheckEdit<FaceOps::OPExtrudeContext>(false, true);
    CheckEdit<FaceOps::OPHauloutContext>(false, true);

    /*
     * Position-only drags must leave independent user property edits intact.
     */
    auto mesh = Shapes::Hexahedron();
    LabelSurface(*mesh, 7);
    const Face face(0);
    auto       context = std::make_shared<FaceOps::OPExtrudeContext>(mesh);
    RequireSurface(FaceOps::OP(mesh).Extrude(&face, 1, context), "Failed to prepare stale edit");
    mesh->GetFaceProperty<uint32_t>("f:sample").Set(face, 31);
    const auto changed = SurfaceState(*mesh);
    RequireSurface(
        context->SetOffset(0.1f, true) && SurfaceState(*mesh) != changed &&
            mesh->GetFaceProperty<uint32_t>("f:sample")[face] == 31 &&
            mesh->IsManifoldTopology(true),
        "Extrusion lost an independent property edit");
    return 0;
}
