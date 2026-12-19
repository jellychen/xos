/**
 * @file operator-catalog-test.cc
 * @brief Exercises migrated Surface and Soup entries on independent named fixtures.
 */

#include "doctor-fixtures.h"
#include "surface-state.h"
#include "surface-topology.h"

#include <convert/soup.h>
#include <convert/surface-mesh.h>
#include <soup/modifier/op.h>
#include <soup/soup.h>
#include <surface/doctor/doctor.h>
#include <surface/embedded/shapes.h>
#include <surface/operator/operator.h>

#include <array>
#include <cmath>
#include <cstdio>
#include <exception>
#include <string_view>
#include <vector>

namespace {

using namespace XOS::TS;
using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;

/**
 * @brief Checks closed geometry separately from the operation's success flag.
 * @param mesh Result of the operation.
 * @param euler Expected Euler characteristic.
 */
void Solid(const Mesh& mesh, int euler = 2) {
    CheckTopology(mesh, 0, euler);
    RequireSurface(
        Doctor::Inspect(mesh).IsClean() && Solids::Volume(mesh) > 0,
        "Invalid closed operator result");
}

/**
 * @brief Checks counts and independent center, normal and incidence calculations.
 */
void CheckMeasurements() {
    auto mesh = std::make_shared<Mesh>();
    Solids::Box(*mesh);
    StatisticsOps::OP stats(mesh);
    VertexOps::OP     vertices(mesh);
    EdgeOps::OP       edges(mesh);
    FaceOps::OP       faces(mesh);
    const Face        face(0);
    const Edge        edge(0);
    const Vertex      vertex(0);
    const Vertex      diagonal[] = {Vertex(0), Vertex(6)};
    RequireSurface(
        vertices.CalcNormal(diagonal, 2) == glm::vec3(0) &&
            faces.CorrectNormal(glm::vec3(0)) == glm::vec3(0),
        "Opposing normals should not produce a nonfinite direction");
    RequireSurface(
        stats.CountOfVertices() == 8 && stats.CountOfEdges() == 12 && stats.CountOfFaces() == 6 &&
            stats.Holes().empty(),
        "Wrong element counts");
    const glm::vec3 center(.5f);
    float           distance = 0;
    RequireSurface(
        glm::distance(stats.VertexCenter(), center) < 1e-6 &&
            stats.VertexCenter(diagonal, 2) == center &&
            stats.VertexMaxDistance(glm::vec3(0), &distance) == Vertex(6) &&
            std::abs(distance - std::sqrt(3.f)) < 1e-6,
        "Wrong box extent");
    RequireSurface(
        vertices.CalcCenter(diagonal) == center && vertices.CalcCenter(diagonal, 2) == center &&
            glm::distance(vertices.CalcNormal(vertex), vertices.CalcNormal(&vertex, 1)) < 1e-6 &&
            glm::length(vertices.CalcNormal(vertex)) > .999f,
        "Wrong vertex measurements");

    /*
     * Check both single-element and selection overloads against the same incident set.
     */
    std::vector<Vertex> points;
    std::vector<Edge>   sides;
    const auto          a = ToGLM(mesh->GetPosition(mesh->GetVertex(edge, 0)));
    const auto          b = ToGLM(mesh->GetPosition(mesh->GetVertex(edge, 1)));
    RequireSurface(
        edges.CalcCenter(edge) == (a + b) * .5f &&
            edges.CalcCenter(&edge, 1) == edges.CalcCenter(edge) &&
            glm::distance(edges.CalcNormal(edge), edges.CalcNormal(&edge, 1)) < 1e-6 &&
            edges.StatisticsAllVertices(&edge, 1, points) && points.size() == 2,
        "Wrong edge measurements");
    points.clear();
    RequireSurface(
        faces.CalcCenter(face) == faces.CalcCenter(&face, 1) &&
            faces.CalcNormal(face) == faces.CalcNormal(&face, 1) &&
            glm::dot(faces.CalcCenter(face) - center, faces.CalcNormal(face)) > .49f &&
            faces.StatisticsAllVertices(&face, 1, points) && points.size() == 4 &&
            faces.StatisticsAllEdges(&face, 1, sides) && sides.size() == 4,
        "Wrong face measurements");

    auto       point = std::make_shared<Mesh>();
    const auto only  = point->AddVertex(1, 1, 1);
    RequireSurface(
        StatisticsOps::OP(point).VertexMaxDistance(glm::vec3(1), &distance) == only &&
            distance == 0,
        "Coincident farthest point was discarded");
}

/**
 * @brief Separates disjoint shells and matches every directed corner and custom column.
 */
void CheckComponents() {
    auto mesh = std::make_shared<Mesh>();
    for (int i = 0; i < 17; ++i) {
        const float x = float(2 * i);
        Solids::Box(*mesh, {x, 0, 0}, {x + 1, 1, 1});
    }
    LabelSurface(*mesh, 27);
    const auto                         original = SurfaceState(*mesh);
    std::vector<std::shared_ptr<Mesh>> parts{nullptr};
    StatisticsOps::OP                  stats(mesh);
    RequireSurface(
        stats.PropagateConnected(nullptr) == 17 && stats.PropagateConnected(&parts) == 17 &&
            parts.size() == 18 && !parts.front(),
        "Component count or append contract failed");
    for (size_t i = 1; i < parts.size(); ++i) {
        auto& part = *parts[i];
        Solid(part);
        RequireSurface(
            part.FacesCount() == 6 && Solids::Volume(part) == 1 &&
                std::abs(StatisticsOps::OP(parts[i]).VertexCenter().x - (2 * (i - 1) + .5)) < 1e-5,
            "Out-of-order or incomplete component");
        const auto vs = part.GetVertexProperty<uint32_t>("v:sample");
        const auto es = part.GetEdgeProperty<uint32_t>("e:sample");
        const auto hs = part.GetHalfedgeProperty<uint32_t>("h:sample");
        const auto fs = part.GetFaceProperty<uint32_t>("f:sample");
        RequireSurface(vs && es && hs && fs, "Component lost user properties");
        for (auto h : part.Halfedges()) {
            const auto p = part.GetPosition(part.FromVertex(h));
            const auto q = part.GetPosition(part.ToVertex(h));
            Halfedge   source;
            for (auto side : mesh->Halfedges()) {
                if (mesh->GetPosition(mesh->FromVertex(side)) == p &&
                    mesh->GetPosition(mesh->ToVertex(side)) == q) {
                    source = side;
                    break;
                }
            }
            RequireSurface(
                source.IsValid() &&
                    vs[part.ToVertex(h)] ==
                        mesh->GetVertexProperty<uint32_t>("v:sample")[mesh->ToVertex(source)] &&
                    es[part.GetEdge(h)] ==
                        mesh->GetEdgeProperty<uint32_t>("e:sample")[mesh->GetEdge(source)] &&
                    hs[h] == mesh->GetHalfedgeProperty<uint32_t>("h:sample")[source] &&
                    fs[part.GetFace(h)] ==
                        mesh->GetFaceProperty<uint32_t>("f:sample")[mesh->GetFace(source)],
                "Wrong component lineage");
        }
    }
    parts.back()->SetPosition(Vertex(0), Point(0));
    RequireSurface(SurfaceState(*mesh) == original, "Component changed its source");
}

/**
 * @brief Checks an independently created triangle pair after removal of the diagonal.
 * @param coplanar Use the angle-based selector instead of removing all interior edges.
 */
void CheckDissolve(bool coplanar) {
    auto       mesh = std::make_shared<Mesh>();
    const auto a    = mesh->AddVertex(0, 0, 0);
    const auto b    = mesh->AddVertex(1, 0, 0);
    const auto c    = mesh->AddVertex(1, 1, 0);
    const auto d    = mesh->AddVertex(0, 1, 0);
    RequireSurface(
        mesh->AddTriangle(a, b, c).IsValid() && mesh->AddTriangle(a, c, d).IsValid(),
        "Triangle pair");
    EdgeOps::OP edit(mesh);
    RequireSurface(
        coplanar ? edit.DissolveCoplanar() : edit.DissolveAllNotBorder(),
        "Dissolve rejected a flat pair");
    CheckTopology(*mesh, 1, 1);
    RequireSurface(
        mesh->FacesCount() == 1 && mesh->EdgesCount() == 4 &&
            Doctor::Inspect(*mesh).IsCleanSurface(),
        "Failed to restore one flat quad");
    MiscOps::OP storage(mesh);
    RequireSurface(
        storage.MemUsageRate() < 1 && storage.GarbageCollection(1) && mesh->EdgesSize() == 4 &&
            mesh->FacesSize() == 1 && storage.MemUsageRate() == 1,
        "Compaction lost live slots");
}

/**
 * @brief Exercises the low-level bevel selection objects and the resulting checked preview.
 */
void CheckSelections() {
    auto           mesh = Shapes::Hexahedron();
    const Edge     e(0);
    const Vertex   v(0);
    Chamfer::E::OP edges(mesh.get());
    edges.AddSelectedEdge(&e);
    Chamfer::E::BevelOptions options;
    options.width_          = .05f;
    options.segments_count_ = 3;
    auto result             = edges.Bevel(&options);
    RequireSurface(
        edges.HasSelectedEdges() && edges.IsSelected(&e) && result &&
            result->FacesCount() > mesh->FacesCount(),
        "Missing edge bevel");
    Solid(*result);
    edges.Clear();
    RequireSurface(!edges.HasSelectedEdges() && !edges.IsSelected(&e), "Stale edge selection");
    Chamfer::V::OP vertices(mesh);
    vertices.AddSelectedVertex(v);
    RequireSurface(
        vertices.HasSelectedVertices() && vertices.IsSelected(v) && vertices.Bevel(.05f) &&
            vertices.GetContext() && !vertices.InsertedFaces().empty(),
        "Missing vertex bevel");
    Solid(*mesh);
    vertices.Clear();
    RequireSurface(
        !vertices.HasSelectedVertices() && !vertices.IsSelected(v), "Stale vertex selection");
}

/**
 * @brief Checks isolated UV preparation and a complete quad strip path.
 */
void CheckPath() {
    auto mesh = Shapes::Hexahedron();
    LabelSurface(*mesh, 33);
    const auto              parent = SurfaceState(*mesh);
    Math3D::LineSegmentPath path;
    bool                    closed = false;
    const Edge              e(0);
    EdgeOps::OP             edges(mesh);
    RequireSurface(
        edges.CalcRingCutLineSegmentSequence(e, &path, &closed) && closed &&
            edges.CalcRingCutLineSegmentSequence(mesh->GetHalfedge(e, 0), &path, &closed) && closed,
        "Closed quad ring not found");
    UVOps::OP chart(mesh, true);
    RequireSurface(
        chart.GetMesh() != mesh && !chart.HasBoundary() && !chart.BreakThrough() &&
            chart.MarkStitchedEdge(e) && chart.MarkStitchedEdge(&e, 1) &&
            chart.GetMesh()->GetEdgeProperty<bool>("e:stitched")[e] &&
            SurfaceState(*mesh) == parent,
        "UV seam escaped its copied mesh");
}

/**
 * @brief Verifies a valid weld plan and a rejected alias cycle independently.
 */
void CheckWeld() {
    auto mesh = Shapes::Hexahedron();
    LabelSurface(*mesh, 43);
    const auto    parent = mesh->MakeSnapshot();
    const auto    before = SurfaceState(*mesh);
    VertexOps::OP edit(mesh);
    RequireSurface(
        !edit.ExplodeIfNonManifold() && !edit.ExplodeIfNonManifold(Vertex(0)) &&
            SurfaceState(*mesh) == before,
        "Split a connected fan");
    std::vector<Vertex> targets, mapped;
    for (auto v : mesh->Vertices()) {
        targets.push_back(v);
    }
    std::swap(targets[0], targets[1]);
    RequireSurface(
        !edit.Weld(targets, &mapped) && mapped.empty() && SurfaceState(*mesh) == before,
        "Weld cycle published");
    std::swap(targets[0], targets[1]);
    const auto h    = mesh->GetHalfedge(Edge(0), 0);
    const auto from = mesh->FromVertex(h), to = mesh->ToVertex(h);
    targets[from.Index()] = to;
    const auto result     = edit.Weld(targets, &mapped);
    RequireSurface(
        result && mapped.size() == 8 && mapped[from.Index()] == mapped[to.Index()] &&
            result->VerticesCount() == 7 && SurfaceState(*parent) == before,
        "Incorrect vertex weld");
    Solid(*result);

    /*
     * Two individually well-formed shells intersect away from the selected
     * edge. Welding must preserve the fans and leave diagnosis to Doctor.
     */
    auto crossed = std::make_shared<Mesh>();
    Solids::Box(*crossed);
    Solids::Box(*crossed, {.5f, .5f, .5f}, {1.5f, 1.5f, 1.5f});
    const auto original = crossed->MakeSnapshot();
    targets.clear();
    for (auto v : crossed->Vertices()) {
        targets.push_back(v);
    }
    targets[0]        = Vertex(1);
    const auto welded = VertexOps::OP(crossed).Weld(targets, &mapped);
    RequireSurface(
        welded && welded->IsManifoldSurface(true) && mapped.size() == 16 &&
            mapped[0] == mapped[1] && original->VerticesCount() == 16 &&
            Doctor::CheckSelfIntersections(*welded) == Doctor::IntersectionStatus::INTERSECTING,
        "Weld lost incidence or the independent intersection report");
}

/**
 * @brief Compares clustered and indexed face operations and exercises whole-mesh overloads.
 * @param name Independently runnable overload.
 */
void CheckOverload(std::string_view name) {
    auto mesh = Shapes::Hexahedron();
    LabelSurface(*mesh, 55);
    const auto saved  = mesh->MakeSnapshot();
    const auto before = SurfaceState(*saved);
    const Face face(0);
    if (name == "normal-offset") {
        RequireSurface(DeformationOps::OP(mesh).VertexNormalOffset(.05f), "Normal offset");
    } else if (name == "split-all") {
        RequireSurface(
            FaceOps::OP(mesh).CenterSplit(nullptr) && mesh->FacesCount() == 24, "All face centers");
    } else if (name == "extrude-cluster" || name == "haulout-cluster") {
        const auto groups = MeshConnectedFacesCluster::Divide(mesh.get(), &face, 1);
        RequireSurface(groups.size() == 1, "Unexpected connected selection");
        auto direct = saved->MakeSnapshot();
        if (name == "extrude-cluster") {
            auto first  = std::make_shared<FaceOps::OPExtrudeContext>(mesh);
            auto second = std::make_shared<FaceOps::OPExtrudeContext>(direct);
            RequireSurface(
                FaceOps::OP(mesh).Extrude(groups.front(), first) &&
                    FaceOps::OP(direct).Extrude(&face, 1, second) && first->SetOffset(.05f) &&
                    second->SetOffset(.05f),
                "Cluster extrusion");
        } else {
            auto first  = std::make_shared<FaceOps::OPHauloutContext>(mesh);
            auto second = std::make_shared<FaceOps::OPHauloutContext>(direct);
            RequireSurface(
                FaceOps::OP(mesh).Haulout(groups.front(), first) &&
                    FaceOps::OP(direct).Haulout(&face, 1, false, second) &&
                    first->SetOffset(.02f) && second->SetOffset(.02f),
                "Cluster inset");
        }
        RequireSurface(SurfaceState(*mesh) == SurfaceState(*direct), "Cluster output differs");
    } else if (name == "flatten-selection") {
        const auto v = mesh->ToVertex(mesh->GetHalfedge(face));
        mesh->SetPosition(v, mesh->GetPosition(v) + Point(.01f, .02f, .03f));
        RequireSurface(FaceOps::OP(mesh).Planarization(&face, 1), "Flatten face set");
    } else if (name == "seam-vertex") {
        UVOps::OP chart(mesh, true);
        RequireSurface(
            chart.MarkStitchedEdge(Edge(0)) && chart.BreakThrough(mesh->GetVertex(Edge(0), 0)) &&
                chart.GetMesh()->FacesCount() == mesh->FacesCount() &&
                SurfaceState(*mesh) == before,
            "Isolated UV seam end");
        return;
    } else if (name == "chamfer-all") {
        RequireSurface(VertexOps::OP(mesh).Chamfer(nullptr, .1f), "Whole vertex chamfer");
    } else if (name == "vertex-extrude-all") {
        RequireSurface(VertexOps::OP(mesh).ExtrusionFace(nullptr, .1f), "All vertex extrusions");
    } else if (name == "expand-selection") {
        const Vertex selection[] = {Vertex(0), Vertex(1)};
        auto         session     = std::make_shared<VertexOps::OPExpandAndShrinkContext>(mesh);
        RequireSurface(
            VertexOps::OP(mesh).ExpandAndShrink(selection, 2, session), "Expand selection");
        session->SetOffset(.01f);
    } else {
        RequireSurface(VertexOps::OP(mesh).NoiseGaussian(.01f, .0001f), "Whole geometry noise");
    }
    Solid(*mesh);
    const auto result = SurfaceState(*mesh);
    RequireSurface(
        result != before && SurfaceState(*saved) == before, "Missing edit or shared write");
    const auto redo = mesh->MakeSnapshot();
    *mesh           = *saved;
    RequireSurface(SurfaceState(*mesh) == before, "Overload rollback");
    *mesh = *redo;
    RequireSurface(SurfaceState(*mesh) == result, "Overload redo");
}

/**
 * @brief Evaluates one Soup operator, checking its indexed geometry via an independent Surface.
 * @param name Requested operation.
 */
void CheckSoup(std::string_view name) {
    const auto original = Shapes::Icosahedron();
    original->SetPosition(Vertex(0), original->GetPosition(Vertex(0)) * Scalar(.9));
    auto mesh = Convert::SurfaceMesh::ToSoup(original.get());
    RequireSurface(mesh && mesh->IsManifoldSurface(true), "Invalid input soup");
    SoupOP edit;
    edit.SetSoup(mesh.get());
    const auto             initial       = mesh->GetPosition(0);
    const auto             initialVolume = Solids::Volume(*original);
    std::vector<glm::vec3> positions;
    for (size_t i = 0; i < mesh->VerticesCount(); ++i) {
        positions.push_back(mesh->GetPosition(i));
    }
    bool accepted = true;
    bool rigid    = false;
    if (name == "soup-transform") {
        glm::mat4 m(1);
        m[3].x = 2;
        edit.Transform(m);
        edit.Transform([](const glm::vec3& p) { return p + glm::vec3(0, 1, 0); });
        RequireSurface(mesh->GetPosition(0) == initial + glm::vec3(2, 1, 0), "Transform order");
        rigid = true;
    } else if (name == "soup-mirror-x") {
        edit.MirrorX();
        rigid = true;
    } else if (name == "soup-mirror-y") {
        edit.MirrorY();
        rigid = true;
    } else if (name == "soup-mirror-z") {
        edit.MirrorZ();
        rigid = true;
    } else if (name == "soup-flip") {
        edit.FlipFace();
        const auto reversed = Convert::SoupConversion::ToMesh(mesh.get());
        RequireSurface(reversed && Solids::Volume(*reversed) < 0, "Flip did not reverse winding");
        edit.FlipFace();
        rigid = true;
    } else if (name == "soup-offset") {
        accepted = edit.NormalOffset(.025f);
    } else if (name == "soup-cubization") {
        accepted = edit.Cubization(.1f);
    } else if (name == "soup-sphericize") {
        accepted = edit.Sphericize(.1f);
    } else if (name == "soup-taper") {
        accepted = edit.Taper(.05f, Math3D::CoordinateDir::PZ);
    } else if (name == "soup-contort") {
        accepted = edit.Contort(.05f, Math3D::CoordinateDir::PX);
    } else if (name == "soup-smoothing") {
        accepted = edit.Smoothing(.02f, nullptr);
    } else if (name == "soup-hull") {
        RequireSurface(!edit.BuildConvexHull(mesh.get()), "Hull overwrote input");
        mesh  = edit.ConvexHull();
        rigid = true;
    } else {
        accepted = edit.NoiseGaussian(.01f, .0001f);
    }
    RequireSurface(
        accepted && mesh && mesh->IsManifoldSurface(true),
        "Soup operation failed or damaged connectivity");
    const auto result = Convert::SoupConversion::ToMesh(mesh.get());
    RequireSurface(result && result->FacesCount() == original->FacesCount(), "Soup face loss");
    Solid(*result);
    if (name.starts_with("soup-mirror-")) {
        const int axis = name.back() - 'x';
        for (size_t i = 0; i < positions.size(); ++i) {
            auto expected  = positions[i];
            expected[axis] = -expected[axis];
            RequireSurface(mesh->GetPosition(i) == expected, "Wrong Soup mirror component");
        }
    }
    if (rigid) {
        RequireSurface(
            std::abs(Solids::Volume(*result) - initialVolume) < 1e-5,
            "Unexpected volume after rigid map or hull");
    } else {
        bool changed = false;
        for (size_t i = 0; i < positions.size(); ++i) {
            changed |= positions[i] != mesh->GetPosition(i);
        }
        RequireSurface(changed, "Soup deformation had no effect");
    }
}

}

/**
 * @brief Runs each requested test on fresh input and reports all failures by name.
 * @param argc Argument count.
 * @param argv Optional case name.
 * @return Nonzero on any failure or an unknown case.
 */
int main(int argc, char** argv) {
    unsigned   count = 0, failures = 0;
    const auto run = [&](std::string_view name, const auto& test) {
        if (argc == 2 && std::string_view(argv[1]) == "--list") {
            std::printf("%.*s\n", int(name.size()), name.data());
            ++count;
            return;
        }
        if (argc > 1 && name != argv[1]) {
            return;
        }
        ++count;
        try {
            test();
        } catch (const std::exception& error) {
            std::fprintf(
                stderr, "%.*s failed with %s\n", int(name.size()), name.data(), error.what());
            ++failures;
        }
    };
    run("measurements", CheckMeasurements);
    run("components", CheckComponents);
    run("dissolve-inner", [] { CheckDissolve(false); });
    run("dissolve-coplanar", [] { CheckDissolve(true); });
    run("bevel-selection", CheckSelections);
    run("path", CheckPath);
    run("weld", CheckWeld);
    for (auto name :
         {"normal-offset",
          "split-all",
          "extrude-cluster",
          "haulout-cluster",
          "flatten-selection",
          "seam-vertex",
          "chamfer-all",
          "vertex-extrude-all",
          "expand-selection",
          "noise-all"}) {
        run(name, [&] { CheckOverload(name); });
    }
    run("chamfer", [] {
        auto mesh = Shapes::Hexahedron();
        RequireSurface(VertexOps::OP(mesh).Chamfer(Vertex(0), nullptr, .125f), "Chamfer rejected");
        Solid(*mesh);
    });
    run("fill-advanced", [] {
        auto mesh = Shapes::Hexahedron();
        mesh->DeleteFace(Face(0));
        const auto holes = StatisticsOps::OP(mesh).Holes();
        RequireSurface(
            holes.size() == 1 && DeformationOps::OP(mesh).FillHoleAdvanced(holes.front()),
            "Advanced fill rejected");
        Solid(*mesh);
    });
    run("hull", [] {
        auto       mesh   = Shapes::Hexahedron();
        const auto result = DeformationOps::OP(mesh).ConvexHull();
        RequireSurface(
            result && std::abs(Solids::Volume(*mesh) - Solids::Volume(*result)) < 1e-5,
            "Hull changed a convex solid");
        Solid(*result);
    });
    run("dump", [] {
        auto mesh = Shapes::Hexahedron();
        RequireSurface(MiscOps::OP(mesh).DumpCxxCode(), "Mesh dump failed");
    });
    for (auto name :
         {"soup-transform",
          "soup-mirror-x",
          "soup-mirror-y",
          "soup-mirror-z",
          "soup-flip",
          "soup-offset",
          "soup-cubization",
          "soup-sphericize",
          "soup-taper",
          "soup-contort",
          "soup-smoothing",
          "soup-hull",
          "soup-noise"}) {
        run(name, [&] { CheckSoup(name); });
    }
    if (argc == 2 && std::string_view(argv[1]) == "--list") {
        return 0;
    }
    std::fprintf(stderr, "Verified %u catalog cases with %u failures\n", count, failures);
    return !count || failures;
}
