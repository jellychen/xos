/**
 * @file operator-polygon-test.cc
 * @brief Verifies polygon edits independently by oriented area, incidence and property lineage.
 */

#include "surface-state.h"
#include "surface-topology.h"

#include <surface/algorithms/triangularization.h>
#include <surface/doctor/doctor.h>
#include <surface/operator/face/face-edgenet.h>
#include <surface/operator/face/grid-fill.h>
#include <surface/operator/face/op.h>

#include <array>
#include <limits>

namespace {
using namespace XOS::TS::Surface;
using namespace XOS::TS::Surface::FaceOps;
using namespace XOS::TS::Test;

/**
 * @brief Constructs an oriented disk with unique face and corner attributes.
 * @param points Boundary vertices in positive order.
 * @return A labeled one-face surface.
 */
std::shared_ptr<Mesh> Disk(const std::vector<Point>& points) {
    auto                mesh = std::make_shared<Mesh>();
    std::vector<Vertex> ring;
    for (const auto& p : points) {
        ring.push_back(mesh->AddVertex(p));
    }
    RequireSurface(mesh->AddFace(ring).IsValid(), "Disk rejected");
    LabelSurface(*mesh, 9);
    return mesh;
}

/**
 * @brief Computes signed area without using the kernel's tessellation.
 * @param mesh Oriented planar disk.
 * @return Sum of twice the positive face areas.
 */
double OrientedArea(const Mesh& mesh) {
    double total = 0;
    for (auto face : mesh.Faces()) {
        double area = 0;
        for (auto h : mesh.Halfedges(face)) {
            const auto& a = mesh.FromVertexPosition(h);
            const auto& b = mesh.ToVertexPosition(h);
            area += double(a[0]) * b[1] - double(b[0]) * a[1];
        }
        RequireSurface(area > 0, "Inverted face");
        total += area;
    }
    return total;
}

/**
 * @brief Checks the complete disk and tests undo and redo on the original object.
 * @param mesh Editable version.
 * @param faces Expected number of output polygons.
 * @param edit Operation returning success.
 */
void CheckEdit(std::shared_ptr<Mesh>& mesh, size_t faces, const auto& edit) {
    auto                  root   = mesh->MakeSnapshot();
    const auto            before = SurfaceState(*root);
    const auto            area   = OrientedArea(*root);
    const auto            labels = root->GetHalfedgeProperty<uint32_t>("h:sample");
    std::vector<uint32_t> expected(root->VerticesSize());
    for (auto h : root->Halfedges(Face(0))) {
        expected[root->ToVertex(h).Index()] = labels[h];
    }
    RequireSurface(edit(), "Valid disk edit refused");
    RequireSurface(mesh->FacesCount() == faces, "Wrong polygon count");
    CheckTopology(*mesh, 1, 1);
    RequireSurface(Doctor::Inspect(*mesh).IsCleanSurface(), "Invalid disk");
    RequireSurface(std::abs(OrientedArea(*mesh) - area) <= area * 1e-10, "Area drift");
    const auto sides  = mesh->GetHalfedgeProperty<uint32_t>("h:sample");
    const auto tags   = mesh->GetFaceProperty<uint32_t>("f:sample");
    const auto source = root->GetFaceProperty<uint32_t>("f:sample")[Face(0)];
    for (auto face : mesh->Faces()) {
        RequireSurface(tags[face] == source, "Lost face tag");
        for (auto h : mesh->Halfedges(face)) {
            const auto v = mesh->ToVertex(h);
            if (v.Index() < expected.size() && expected[v.Index()]) {
                RequireSurface(sides[h] == expected[v.Index()], "Lost boundary corner");
                RequireSurface(mesh->GetPosition(v) == root->GetPosition(v), "Moved boundary");
            }
        }
    }
    auto       redo  = mesh->MakeSnapshot();
    const auto after = SurfaceState(*redo);
    RequireSurface(after != before && SurfaceState(*root) == before, "COW isolation failed");
    *mesh = *root;
    RequireSurface(SurfaceState(*mesh) == before, "Failed undo");
    *mesh = *redo;
    RequireSurface(SurfaceState(*mesh) == after, "Failed redo");
}

/**
 * @brief Exercises a concave notch, both quad choices and coordinates beyond float area range.
 */
void CheckTriangles() {
    for (auto scale : {1.0f, 1e12f}) {
        auto mesh = Disk(
            {Point(0, 0, 0),
             Point(3 * scale, 0, 0),
             Point(3 * scale, 3 * scale, 0),
             Point(2 * scale, 3 * scale, 0),
             Point(2 * scale, scale, 0),
             Point(scale, scale, 0),
             Point(scale, 3 * scale, 0),
             Point(0, 3 * scale, 0)});
        CheckEdit(mesh, 6, [&] { return OP(mesh).Triangulate(); });
        auto saved = mesh->MakeSnapshot();
        RequireSurface(OP(mesh).Triangulate() && mesh->SharesStateWith(*saved), "Triangle no-op");
        auto quad =
            Disk({Point(0, 0, 0), Point(scale, 0, 0), Point(scale, scale, 0), Point(0, scale, 0)});
        CheckEdit(quad, 2, [&] { return OP(quad).Triangulate(); });
    }

    for (unsigned n = 5; n <= 48; ++n) {
        std::vector<Point> ring;
        for (unsigned i = 0; i < n; ++i) {
            const double angle = 2 * std::numbers::pi * i / n;
            const double r     = (i % 2) ? 0.55 : 1;
            ring.emplace_back(r * std::cos(angle), r * std::sin(angle), 0);
        }
        auto mesh = Disk(ring);
        CheckEdit(mesh, n - 2, [&] {
            Triangulate(*mesh, Face());
            Triangulate(*mesh, Face(0));
            return mesh->IsTriangleMesh();
        });
    }

    auto flat  = Disk({Point(0, 0, 0), Point(1, 0, 0), Point(2, 0, 0), Point(3, 0, 0)});
    auto saved = flat->MakeSnapshot();
    RequireSurface(
        OP(flat).Triangulate() && flat->FacesCount() == 2 && flat->IsManifoldTopology() &&
            Doctor::Inspect(*flat).degenerate_faces_.size() == 2 && saved->FacesCount() == 1,
        "Flat ring did not split into two topological triangles");
    *flat = *saved;
    flat->SetPosition(Vertex(2), Point(std::numeric_limits<float>::infinity(), 1, 0));
    saved = flat->MakeSnapshot();
    Triangulate(*flat, Face(0));
    RequireSurface(
        !OP(flat).Triangulate() && flat->SharesStateWith(*saved), "Nonfinite ring changed");
    auto crossed =
        Disk({Point(0, 0, 0), Point(2, 2, 0), Point(0, 2, 0), Point(2, 0, 0), Point(1, -1, 0)});
    const auto source = crossed->MakeSnapshot();
    const auto before = SurfaceState(*source);
    RequireSurface(
        OP(crossed).Triangulate() && crossed->FacesCount() == 3 && crossed->IsTriangleMesh() &&
            crossed->IsManifoldTopology() && SurfaceState(*source) == before &&
            !Doctor::Inspect(*crossed).IsCleanSurface(),
        "Crossed ring did not retain its disk topology");
}

/**
 * @brief Checks duplicate and crossing cuts, pruned trees, detached cycles and seam inheritance.
 */
void CheckNetworks() {
    auto       mesh = Disk({Point(0, 0, 0), Point(4, 0, 0), Point(4, 4, 0), Point(0, 4, 0)});
    const Face f(0);
    const FaceEdgeNetEdge ac{Vertex(0), Vertex(2)}, bd{Vertex(1), Vertex(3)};
    const auto            rejects = [&](const std::vector<FaceEdgeNetEdge>& cuts) {
        const auto before = SurfaceState(*mesh);
        RequireSurface(
            !SplitFaceEdgeNet(mesh.get(), f, cuts) && SurfaceState(*mesh) == before,
            "Rejected network mutated the mesh");
    };
    rejects({});
    rejects({
        {Vertex(), Vertex(1)}
    });
    rejects({
        {Vertex(1), Vertex(1)}
    });
    rejects({
        {Vertex(1), Vertex(2)}
    });
    rejects({ac, bd});
    RequireSurface(
        !GridFillFace(mesh.get(), f) && !GridFillFace(nullptr, f), "Invalid grid accepted");
    auto       tree = mesh->MakeSnapshot();
    const auto a = mesh->AddVertex(1, 1, 0), b = mesh->AddVertex(3, 1, 0);
    rejects({
        {Vertex(0), a},
        {        a, b}
    });
    const auto                           c = mesh->AddVertex(2, 3, 0);
    const std::array<FaceEdgeNetEdge, 3> island{
        {{a, b}, {b, c}, {c, a}}
    };
    CheckEdit(mesh, 3, [&] { return SplitFaceEdgeNet(mesh.get(), f, island); });
    mesh = tree;
    const std::array<FaceEdgeNetEdge, 3> cuts{
        {ac, ac, {Vertex(1), Vertex(2)}}
    };
    CheckEdit(mesh, 2, [&] { return SplitFaceEdgeNet(mesh.get(), f, cuts); });
}

/**
 * @brief Exercises rectangular grids with and without interpolated interior points.
 */
void CheckGrid() {
    for (int x = 2; x <= 7; ++x) {
        for (int y = 1; y <= 6; ++y) {
            std::vector<Point> ring;
            for (int i = 0; i < x; ++i) {
                ring.emplace_back(i, 0, 0);
            }
            for (int i = 0; i < y; ++i) {
                ring.emplace_back(x, i, 0);
            }
            for (int i = x; i > 0; --i) {
                ring.emplace_back(i, y, 0);
            }
            for (int i = y; i > 0; --i) {
                ring.emplace_back(0, i, 0);
            }
            auto mesh = Disk(ring);
            CheckEdit(mesh, x * y, [&] { return GridFillFace(mesh.get(), Face(0)); });
            RequireSurface(
                mesh->VerticesCount() == size_t((x + 1) * (y + 1)) && mesh->IsQuadMesh(),
                "Wrong grid dimensions");
            auto       invalid  = Disk(ring);
            const auto isolated = invalid->AddVertex(1, 1, 1);
            const auto saved    = invalid->MakeSnapshot();
            RequireSurface(
                GridFillFace(invalid.get(), Face(0)) && invalid->FacesCount() == size_t(x * y) &&
                    saved->FacesCount() == 1 && invalid->IsIsolated(isolated) &&
                    Doctor::Inspect(*invalid).isolated_vertices_ == std::vector<Vertex>{isolated},
                "Grid fill visited an unrelated isolated vertex");
        }
    }
}
}

/**
 * @brief Runs polygon topology, geometry and history regressions.
 * @return Zero if all checks pass.
 */
int main() {
    CheckTriangles();
    CheckNetworks();
    CheckGrid();
    return 0;
}
