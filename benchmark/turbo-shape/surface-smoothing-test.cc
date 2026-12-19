/**
 * @file surface-smoothing-test.cc
 * @brief Verifies explicit smoothing against direct neighborhood averages without Eigen.
 */

#include "surface-state.h"
#include "surface-topology.h"

#include <surface/algorithms/smoothing.h>
#include <surface/doctor/doctor.h>
#include <surface/operator/deformation/op.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;

/**
 * @brief Checks that narrowing affects geometry alone and leaves caller-owned undo intact.
 */
void CheckCollapsedResult() {
    auto       mesh = std::make_shared<Mesh>();
    const auto a = mesh->AddVertex(1, 1, 1), b = mesh->AddVertex(-1, -1, 1),
               c = mesh->AddVertex(-1, 1, -1), d = mesh->AddVertex(1, -1, -1);
    RequireSurface(
        mesh->AddTriangle(a, b, c).IsValid() && mesh->AddTriangle(a, d, b).IsValid() &&
            mesh->AddTriangle(b, d, c).IsValid() && mesh->AddTriangle(c, d, a).IsValid(),
        "Cannot construct tetrahedron");
    LabelSurface(*mesh, 8);
    CheckTopology(*mesh, 0, 2);
    const auto parent = mesh->MakeSnapshot();
    const auto before = SurfaceState(*mesh);
    RequireSurface(
        DeformationOps::OP(mesh).Smoothing(256, true) && mesh->IsManifoldTopology(true) &&
            !Doctor::Inspect(*mesh).IsClean() && SurfaceState(*parent) == before,
        "Smoothing changed the tetrahedron links or lost the original");
    const auto collapsed = SurfaceState(*mesh);
    *mesh                = *parent;
    ExplicitSmoothing(*mesh, 256, true);
    RequireSurface(SurfaceState(*mesh) == collapsed, "Smoothing entry points disagreed");
    *mesh             = *parent;
    const auto points = mesh->GetVertexProperty<Point>("v:point");
    RequireSurface(
        TryExplicitSmoothing(*mesh, 1, true) && points[a][0] == Scalar(1.0 / 3.0) &&
            SurfaceState(*parent) == before,
        "Recovery after a rejected edit lost positions or property handles");
    mesh->SetNextHalfedge(Halfedge(0), Halfedge(0));
    const auto invalid = mesh->MakeSnapshot();
    RequireSurface(
        !TryExplicitSmoothing(*mesh, 1, false) && !TryExplicitSmoothing(*mesh, 1, true) &&
            mesh->SharesStateWith(*invalid),
        "Invalid input reached an unbounded traversal");
}

/**
 * @brief Reads one vertex into an independent double-precision array.
 * @param mesh Reference surface.
 * @param vertex Live vertex.
 * @return Coordinates used to compute the expected stencil.
 */
glm::dvec3 Position(const Mesh& mesh, Vertex vertex) {
    const auto& p = mesh.GetPosition(vertex);
    return {p[0], p[1], p[2]};
}

/**
 * @brief Computes the cotangent opposite a single directed triangle edge.
 * @param mesh Initial triangular mesh.
 * @param side Directed edge, possibly on an unfilled boundary.
 * @return Signed cotangent or zero when the incident face is missing.
 */
double Cotangent(const Mesh& mesh, Halfedge side) {
    if (mesh.IsBoundary(side)) {
        return 0;
    }
    const auto opposite = Position(mesh, mesh.ToVertex(mesh.NextHalfedge(side)));
    const auto a        = Position(mesh, mesh.FromVertex(side)) - opposite;
    const auto b        = Position(mesh, mesh.ToVertex(side)) - opposite;
    return glm::dot(a, b) / glm::length(glm::cross(a, b));
}

/**
 * @brief Independently computes the expected half-step from an undirected edge list.
 * @param mesh Initial geometry with fixed edge weights.
 * @param uniform Whether to use equal weights instead of opposite angles.
 * @param passes Number of simultaneous updates.
 * @return Double-precision positions indexed by the original physical vertex slots.
 */
std::vector<glm::dvec3> Expected(const Mesh& mesh, bool uniform, unsigned passes) {
    std::vector<glm::dvec3> points(mesh.VerticesSize());
    std::vector<double>     weights(mesh.EdgesSize());
    std::vector<double>     degree(mesh.VerticesSize());
    for (auto v : mesh.Vertices()) {
        points[v.Index()] = Position(mesh, v);
    }

    /*
     * Clamp only after adding both incident contributions. Per-face clamping
     * would change the average on obtuse triangles.
     */
    for (auto e : mesh.Edges()) {
        const auto   a = mesh.GetHalfedge(e, 0), b = mesh.GetHalfedge(e, 1);
        const double weight =
            uniform ? 1.0 : std::max(0.0, Cotangent(mesh, a) + Cotangent(mesh, b));
        weights[e.Index()] = weight;
        degree[mesh.ToVertex(a).Index()] += weight;
        degree[mesh.ToVertex(b).Index()] += weight;
    }
    std::vector<glm::dvec3> sums(mesh.VerticesSize());
    for (unsigned pass = 0; pass < passes; ++pass) {
        std::fill(sums.begin(), sums.end(), glm::dvec3(0));
        for (auto e : mesh.Edges()) {
            const auto a = mesh.GetVertex(e, 0).Index(), b = mesh.GetVertex(e, 1).Index();
            sums[a] += weights[e.Index()] * points[b];
            sums[b] += weights[e.Index()] * points[a];
        }
        for (auto v : mesh.Vertices()) {
            const auto i = v.Index();
            if (!mesh.IsBoundary(v) && degree[i] > 0) {
                points[i] = 0.5 * (points[i] + sums[i] / degree[i]);
            }
        }
    }
    return points;
}

/**
 * @brief Compares simultaneous updates, boundary constraints and COW branches.
 * @param mesh Source surface with four labeled property domains.
 * @param uniform Whether to average neighbors uniformly.
 * @param passes Number of explicit iterations.
 * @return Maximum absolute coordinate difference from the independent formula.
 */
double Check(const Mesh& mesh, bool uniform, unsigned passes) {
    const auto source   = SurfaceState(mesh);
    const auto expected = Expected(mesh, uniform, passes);
    auto       result   = mesh.MakeSnapshot();
    RequireSurface(DeformationOps::OP(result).Smoothing(passes, uniform), "Smoothing failed");
    CheckTopology(*result);
    size_t changed = 0;
    double worst   = 0;
    for (auto v : mesh.Vertices()) {
        const auto actual = Position(*result, v);
        const auto start  = Position(mesh, v);
        if (mesh.IsBoundary(v) || !passes) {
            RequireSurface(actual == start, "A pinned vertex moved");
        }
        changed += actual != start;
        for (int axis = 0; axis < 3; ++axis) {
            const double error = std::abs(actual[axis] - expected[v.Index()][axis]);
            RequireSurface(error < 0.000001, "Smoothing deviated from an independent half-step");
            worst = std::max(worst, error);
        }
        result->SetPosition(v, mesh.GetPosition(v));
    }
    RequireSurface(changed || !passes, "The modifier silently returned its input");
    RequireSurface(
        SurfaceState(*result) == source && SurfaceState(mesh) == source,
        "Smoothing modified topology, attributes or its COW parent");
    return worst;
}

}

/**
 * @brief Checks open and closed meshes, including holes before garbage collection.
 * @return Zero after both independent stencils agree and all mandatory edits are observable.
 */
int main() {
    CheckCollapsedResult();
    double worst = 0;
    for (auto kind : {SampleKind::SHEET, SampleKind::TUBE, SampleKind::TORUS}) {
        auto mesh = MakeSample(kind, 64, 44, true, 471);
        LabelSurface(*mesh, 471);
        for (auto v : mesh->Vertices()) {
            auto position = mesh->GetPosition(v);
            position[2] += 0.003 * std::sin(v.Index() * 1.83);
            mesh->SetPosition(v, position);
        }

        /*
         * A user-owned column with the same name must survive the compact work copy.
         */
        auto tags = mesh->AddVertexProperty<unsigned>("v:smoothing:source", 27);
        for (bool deleted : {false, true}) {
            if (deleted) {
                mesh->DeleteVertex(Vertex(1195));
                RequireSurface(
                    mesh->VerticesSize() > mesh->VerticesCount(),
                    "Expected a noncompact index range");
            }
            CheckTopology(*mesh);
            for (bool uniform : {true, false}) {
                for (unsigned passes : {0u, 1u, 3u, 10u}) {
                    worst = std::max(worst, Check(*mesh, uniform, passes));
                }
            }
            RequireSurface(tags[Vertex(0)] == 27, "Scratch mapping overwrote user labels");
        }
    }
    std::printf("48 explicit smoothing checks, maximum coordinate error %.9g\n", worst);
}
