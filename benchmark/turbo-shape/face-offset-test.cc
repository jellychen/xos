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

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <limits>
#include <string_view>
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

/**
 * @brief Checks all face subsets of a three-by-three sheet, including pinched selections and holes.
 * @param inset Select shared inset walls or a region extrusion.
 */
void CheckRegions(bool inset) {
    auto root = MakeSample(SampleKind::SHEET, 3, 3, false, 0);
    LabelSurface(*root, 23);
    const auto original = SurfaceState(*root);
    for (unsigned bits = 1; bits < 512; ++bits) {
        /*
         * Count only exposed sides independently. Every selected internal edge
         * must retain both of its assigned faces after the edit.
         */
        std::vector<Face>     faces;
        std::vector<Halfedge> rim, internal;
        for (auto f : root->Faces()) {
            if (!(bits & (1u << f.Index()))) {
                continue;
            }
            faces.push_back(f);
            for (auto h : root->Halfedges(f)) {
                const auto neighbor = root->GetFace(root->OppositeHalfedge(h));
                const bool shared   = neighbor.IsValid() && (bits & (1u << neighbor.Index()));
                (shared ? internal : rim).push_back(h);
            }
        }
        /*
         * Duplicate and reorder the selection to exercise set semantics.
         */
        faces.push_back(faces.front());
        std::reverse(faces.begin(), faces.end());
        auto        mesh = root->MakeSnapshot();
        FaceOps::OP edit(mesh);
        auto        lift   = std::make_shared<FaceOps::OPExtrudeContext>(mesh);
        auto        shrink = std::make_shared<FaceOps::OPHauloutContext>(mesh);
        const bool  ok     = inset ? edit.Inset(faces.data(), faces.size(), false, shrink)
                                   : edit.Extrude(faces.data(), faces.size(), lift);
        const bool  closed = !inset && bits == 511;
        RequireSurface(
            ok && mesh->FacesCount() == root->FacesCount() + rim.size() + (closed ? 9 : 0) &&
                mesh->VerticesCount() == root->VerticesCount() + rim.size() + (closed ? 4 : 0) &&
                mesh->EdgesCount() == root->EdgesCount() + 2 * rim.size() + (closed ? 12 : 0),
            "Unexpected internal wall, missing hole or duplicate corner");
        const auto walls = mesh->MakeSnapshot();
        RequireSurface(
            inset ? shrink->SetOffset(.03125f) : lift->SetOffset(.03125f, true),
            "Region drag failed");
        CheckTopology(*mesh, closed ? 0 : 1, closed ? 2 : 1);
        for (auto vertex : mesh->Vertices()) {
            walls->SetPosition(vertex, mesh->GetPosition(vertex));
        }
        RequireSurface(SurfaceState(*walls) == SurfaceState(*mesh), "Drag rebuilt a contour");
        for (auto h : internal) {
            RequireSurface(
                mesh->GetFace(h) == root->GetFace(h) &&
                    mesh->GetHalfedgeProperty<uint32_t>("h:sample")[h] ==
                        root->GetHalfedgeProperty<uint32_t>("h:sample")[h],
                "Interior edge or UV corner lost its identity");
        }
        for (auto h : rim) {
            const auto up    = mesh->NextHalfedge(h);
            const auto cap   = mesh->OppositeHalfedge(mesh->NextHalfedge(up));
            const auto moved = mesh->ToVertex(up);
            const auto f     = root->GetFace(h);
            RequireSurface(
                mesh->GetFace(cap) == f && mesh->Valence(mesh->GetFace(h)) == 4 &&
                    mesh->GetFaceProperty<uint32_t>("f:sample")[mesh->GetFace(h)] ==
                        root->GetFaceProperty<uint32_t>("f:sample")[f] &&
                    mesh->GetVertexProperty<uint32_t>("v:sample")[moved] ==
                        root->GetVertexProperty<uint32_t>("v:sample")[root->ToVertex(h)] &&
                    mesh->GetEdgeProperty<uint32_t>("e:sample")[mesh->GetEdge(cap)] ==
                        root->GetEdgeProperty<uint32_t>("e:sample")[root->GetEdge(h)] &&
                    mesh->GetHalfedgeProperty<uint32_t>("h:sample")[cap] ==
                        root->GetHalfedgeProperty<uint32_t>("h:sample")[h],
                "Wall lost source attributes");
            const auto delta =
                ToGLM(mesh->GetPosition(moved)) - ToGLM(root->GetPosition(root->ToVertex(h)));
            const auto edge = ToGLM(root->HalfedgeDir(h));
            const auto expected =
                inset ? glm::normalize(glm::cross(glm::vec3(0, 0, 1), edge)) : glm::vec3(0, 0, 1);
            RequireSurface(
                std::abs(glm::dot(delta, expected) - .03125f) < 1.e-6f, "Uneven region offset");
        }
        for (auto f : faces) {
            for (auto v : mesh->Vertices(f)) {
                RequireSurface(
                    mesh->GetPosition(v)[2] == (inset ? 0.0f : .03125f),
                    "Interior cap vertex left behind");
            }
        }
        const auto redo   = mesh->MakeSnapshot();
        const auto result = SurfaceState(*mesh);
        *mesh             = *root;
        RequireSurface(SurfaceState(*mesh) == original, "Region undo mismatch");
        *mesh = *redo;
        RequireSurface(SurfaceState(*mesh) == result, "Region redo mismatch");
    }
}

/**
 * @brief Emits a directed mesh from an independently supplied Blender comparison case.
 * @return Zero after topology and rollback checks outside the operator.
 */
int ExportRegion() {
    size_t vertices = 0, faces = 0, selected = 0;
    bool   inset = false;
    std::cin >> vertices >> faces >> selected >> inset;
    auto mesh = std::make_shared<Mesh>();
    for (size_t i = 0; i < vertices; ++i) {
        float x, y, z;
        std::cin >> x >> y >> z;
        mesh->AddVertex(x, y, z);
    }
    for (size_t i = 0; i < faces; ++i) {
        size_t count = 0;
        std::cin >> count;
        std::vector<Vertex> loop;
        for (size_t j = 0; j < count; ++j) {
            size_t index;
            std::cin >> index;
            loop.emplace_back(index);
        }
        RequireSurface(mesh->AddFace(loop).IsValid(), "Invalid comparison face");
    }
    std::vector<Face> selection;
    for (size_t i = 0; i < selected; ++i) {
        size_t index;
        std::cin >> index;
        selection.emplace_back(index);
    }
    RequireSurface(std::cin.good(), "Incomplete region input");
    LabelSurface(*mesh, 77);
    const auto saved = mesh->MakeSnapshot();
    const auto state = SurfaceState(*mesh);
    CheckTopology(*mesh);
    FaceOps::OP edit(mesh);
    if (inset) {
        auto tool = std::make_shared<FaceOps::OPHauloutContext>(mesh);
        RequireSurface(
            edit.Inset(selection.data(), selected, false, tool) && tool->SetOffset(.0625f),
            "Inset failed");
    } else {
        auto tool = std::make_shared<FaceOps::OPExtrudeContext>(mesh);
        RequireSurface(
            edit.Extrude(selection.data(), selected, tool) && tool->SetOffset(.0625f, true),
            "Extrusion failed");
    }
    CheckTopology(*mesh);
    std::cout << mesh->VerticesCount() << ' ' << mesh->FacesCount() << '\n'
              << std::setprecision(12);
    for (auto vertex : mesh->Vertices()) {
        const auto& p = mesh->GetPosition(vertex);
        std::cout << p[0] << ' ' << p[1] << ' ' << p[2] << '\n';
    }
    for (auto face : mesh->Faces()) {
        for (auto v : mesh->Vertices(face)) {
            std::cout << v.Index() << ' ';
        }
        std::cout << '\n';
    }
    *mesh = *saved;
    RequireSurface(SurfaceState(*mesh) == state, "Rollback mismatch");
    return 0;
}

}

/**
 * @brief Exercises both face tools, connected and separate selection, and stale edits.
 * @param argc Argument count.
 * @param argv Optional --region for the Blender fixture driver.
 * @return Zero if every accepted preview is closed and every rejected edit is atomic.
 */
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--region") {
        return ExportRegion();
    }
    CheckRegions(false);
    CheckRegions(true);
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
