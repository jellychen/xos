/**
 * @file surface-intersections-test.cc
 * @brief Exercises contacts independently of manifold incidence and of the modeling operators.
 */

#include "surface-state.h"
#include "surface-topology.h"

#include <surface/algorithms/intersections.h>
#include <surface/operator/edge/op.h>
#include <surface/operator/face/op.h>
#include <surface/operator/vertex/op.h>

#if defined(TS_HAS_MODIFIER)
#include <surface/modifier/modifier-stack.h>
#endif

#include <array>
#include <cmath>
#include <cstdio>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;
using Points = std::array<glm::dvec3, 3>;

/**
 * @brief Applies an invertible integer shear, translation and power-of-two scaling.
 * @param p Exact dyadic coordinates of the input specimen.
 * @param seed Chooses a scale, coordinate permutation, sign and shear.
 * @return A representable point preserving the specimen's contact type.
 */
Point Transform(const glm::dvec3& p, unsigned seed) {
    const auto scale = std::ldexp(1.0, int(seed % 31) - 15);
    const auto xy    = int(seed % 7) - 3;
    const auto yz    = int(seed / 7 % 5) - 2;
    const auto sign  = seed % 2 ? 1 : -1;
    const auto point = glm::dvec3(p.x + xy * p.y + 7, p.y + yz * p.z - 3, sign * p.z + 2);
    return Point(
        point[seed % 3] * scale, point[(seed + 1) % 3] * scale, point[(seed + 2) % 3] * scale);
}

/**
 * @brief Compares two disconnected triangles with an analytic contact classification.
 * @param other Second triangle in the same untransformed reference frame.
 * @param valid True for strict separation.
 * @param seed Affine transformation and corner permutation selector.
 */
void CheckPair(const Points& other, bool valid, unsigned seed) {
    Mesh       mesh;
    const auto add = [&](const Points& triangle, unsigned offset) {
        std::array<Vertex, 3> ring;
        for (unsigned i = 0; i < 3; ++i) {
            ring[i] = mesh.AddVertex(Transform(triangle[(i + offset) % 3], seed));
        }
        if (offset % 2) {
            std::swap(ring[0], ring[1]);
        }
        RequireSurface(mesh.AddTriangle(ring[0], ring[1], ring[2]).IsValid(), "Bad specimen");
    };
    add(
        {
            {{0, 0, 0}, {4, 0, 0}, {0, 4, 0}}
    },
        seed);
    add(other, seed / 3);
    CheckTopology(mesh, 2, 2);
    RequireSurface(mesh.IsManifoldSurface(), "Incidence check rejected two valid discs");
    if (IsManifoldWithoutIntersections(mesh) != valid) {
        std::fprintf(stderr, "Contact mismatch at seed %u, expected %d\n", seed, int(valid));
        throw std::runtime_error("Unexpected geometric contact classification");
    }
}

/**
 * @brief Separates valid edge and vertex adjacency from folds and coincident copies.
 */
void CheckNeighbors() {
    Mesh       mesh;
    const auto a = mesh.AddVertex(0, 0, 0), b = mesh.AddVertex(2, 0, 0);
    const auto c = mesh.AddVertex(0, 2, 0), d = mesh.AddVertex(0, -2, 0);
    mesh.AddTriangle(a, b, c);
    mesh.AddTriangle(b, a, d);
    RequireSurface(IsManifoldWithoutIntersections(mesh), "Common edge was treated as collision");
    mesh.SetPosition(d, Point(0.5, 0.5, 0));
    RequireSurface(
        mesh.IsManifoldSurface() && !IsManifoldWithoutIntersections(mesh),
        "Coplanar fold accepted");
    mesh.SetPosition(d, Point(0.5, 0.5, 0.001));
    RequireSurface(IsManifoldWithoutIntersections(mesh), "Distinct dihedral angle rejected");
    mesh.SetPosition(d, Point(0, -2, 0));
    const auto e = mesh.AddVertex(-2, 0, 0);
    mesh.AddTriangle(d, a, e);
    RequireSurface(IsManifoldWithoutIntersections(mesh), "Shared fan vertex rejected");
    mesh.SetPosition(e, Point(1, 1, 0));
    RequireSurface(
        mesh.IsManifoldSurface() && !IsManifoldWithoutIntersections(mesh),
        "Neighbor overlap beyond a shared vertex escaped");

    /*
     * A pair of reversed triangles is topologically a closed two-face surface
     * but occupies a single geometric triangle twice.
     */
    Mesh doubled;
    doubled.AddVertex(0, 0, 0);
    doubled.AddVertex(1, 0, 0);
    doubled.AddVertex(0, 1, 0);
    doubled.AddTriangle(Vertex(0), Vertex(1), Vertex(2));
    doubled.AddTriangle(Vertex(2), Vertex(1), Vertex(0));
    RequireSurface(!IsManifoldWithoutIntersections(doubled, true), "Coincident shell accepted");
}

/**
 * @brief Checks large accelerated and compacted inputs against their known topology.
 */
void CheckSurfaces() {
    for (auto kind : {SampleKind::SHEET, SampleKind::TUBE, SampleKind::PRISM, SampleKind::TORUS}) {
        for (bool triangular : {false, true}) {
            auto       mesh  = MakeSample(kind, 47, 43, triangular, 128, true);
            const bool solid = kind == SampleKind::TORUS || kind == SampleKind::PRISM;
            RequireSurface(
                IsManifoldWithoutIntersections(*mesh) &&
                    IsManifoldWithoutIntersections(*mesh, true) == solid,
                "Simple reference surface rejected");
            /*
             * On an open grid the first cut touches the rim at just one point.
             * Splitting the vertex repairs incidence but leaves a geometric contact.
             */
            auto raw = mesh->MakeSnapshot();
            raw->DeleteFace(Face(33));
            RequireSurface(
                raw->IsManifoldSurface() && IsManifoldWithoutIntersections(*raw) == solid,
                "Coincident split vertex was not distinguished from a clean hole");
            auto operation = mesh->MakeSnapshot();
            RequireSurface(
                FaceOps::OP(operation).Delete(Face(33)) == solid &&
                    (solid || operation->SharesStateWith(*mesh)),
                "Boundary pinch escaped the deletion transaction");

            RequireSurface(FaceOps::OP(mesh).Delete(Face(550)), "Interior deletion rejected");
            RequireSurface(
                IsManifoldWithoutIntersections(*mesh) &&
                    !IsManifoldWithoutIntersections(*mesh, true),
                "Deleted face mishandled");
            mesh->GarbageCollection();
            RequireSurface(IsManifoldWithoutIntersections(*mesh), "Compaction changed validity");
            mesh->SetNextHalfedge(Halfedge(5), Halfedge(5));
            RequireSurface(!IsManifoldWithoutIntersections(*mesh), "Invalid loop escaped");
        }
    }
}

/**
 * @brief Checks that bad selections and late boundary pinches leave every COW column untouched.
 */
void CheckDeletion() {
    auto mesh = MakeSample(SampleKind::SHEET, 8, 8, false, 13);
    LabelSurface(*mesh, 13);
    const auto   saved       = mesh->MakeSnapshot();
    const auto   initial     = SurfaceState(*mesh);
    const Vertex vertices[]  = {Vertex(40), Vertex()};
    const Edge   edges[]     = {Edge(9), Edge()};
    const Face   invalid[]   = {Face(0), Face()};
    const Face   separated[] = {Face(18), Face(27)};
    RequireSurface(
        !VertexOps::OP(mesh).Delete(vertices, 2) && !EdgeOps::OP(mesh).Delete(edges, 2) &&
            !FaceOps::OP(mesh).Delete(invalid, 2) && !FaceOps::OP(mesh).Delete(separated, 2) &&
            mesh->SharesStateWith(*saved) && SurfaceState(*mesh) == initial,
        "Invalid selection or late pinch changed the live version");

    /*
     * The same diagonal removal becomes legal after taking out the adjacent
     * face. A duplicate in the selection must not erase that face twice.
     */
    const Face patch[] = {Face(18), Face(27), Face(19), Face(19)};
    const auto labels  = mesh->GetFaceProperty<uint32_t>("f:sample");
    const auto value   = labels[Face(0)];
    RequireSurface(
        FaceOps::OP(mesh).Delete(patch, 4) && mesh->FacesCount() == 61 &&
            labels[Face(0)] == value && SurfaceState(*saved) == initial,
        "Complete deletion patch rejected or invalidated property handles");
    CheckTopology(*mesh, 2, 0);
    *mesh = *saved;
    RequireSurface(SurfaceState(*mesh) == initial, "Deletion rollback changed the mesh");
}

#if defined(TS_HAS_MODIFIER)
/**
 * @brief Ensures a legal halfedge complex with a new geometric overlap cannot be published.
 */
void CheckStack() {
    auto mesh = std::make_shared<Mesh>();
    for (int z : {0, 1}) {
        const auto a = mesh->AddVertex(0, 0, z);
        const auto b = mesh->AddVertex(2, 0, z);
        const auto c = mesh->AddVertex(0, 2, z);
        mesh->AddTriangle(a, b, c);
    }
    LabelSurface(*mesh, 20);
    const auto    input = SurfaceState(*mesh);
    ModifierStack stack;
    stack.Append([](auto& work) {
        work->SetPosition(Vertex(3), Point(0.5, 0.5, -1));
        return true;
    });
    bool reached = false;
    stack.Append([&](auto&) {
        reached = true;
        return true;
    });
    RequireSurface(
        !stack.Preview(*mesh) && !stack.Apply(*mesh) && !reached && SurfaceState(*mesh) == input &&
            stack.Count() == 2,
        "Stack exposed a crossing, ran its suffix or consumed a rejected operation");
    RequireSurface(stack.Remove(0) && stack.Apply(*mesh) && reached, "Stack could not recover");
}
#endif

}

/**
 * @brief Repeats ten reference configurations at different scales and in different frames.
 * @return Zero if all contact and rollback requirements hold.
 */
int main() {
    for (unsigned seed = 0; seed < 1000; ++seed) {
        CheckPair(
            {
                {{1, 1, -1}, {1, 1, 1}, {2, 1, 1}}
        },
            false,
            seed);
        CheckPair(
            {
                {{3, 3, -1}, {3, 3, 1}, {4, 3, 1}}
        },
            true,
            seed);
        CheckPair(
            {
                {{1, 1, 0}, {2, 1, 0}, {1, 2, 0}}
        },
            false,
            seed);
        CheckPair(
            {
                {{3, 3, 0}, {4, 3, 0}, {3, 4, 0}}
        },
            true,
            seed);
        CheckPair(
            {
                {{0, 0, 0}, {-1, -1, 0}, {0, -1, 0}}
        },
            false,
            seed);
        CheckPair(
            {
                {{0, 0, 0}, {4, 0, 0}, {0, 4, 0}}
        },
            false,
            seed);
        CheckPair(
            {
                {{1, 0, 0}, {3, 0, 0}, {2, -1, 0}}
        },
            false,
            seed);
        CheckPair(
            {
                {{1, 1, 0.0009765625}, {2, 1, 0.0009765625}, {1, 2, 0.0009765625}}
        },
            true,
            seed);
        CheckPair(
            {
                {{-1, 2, 0}, {5, 2, 0}, {2, 5, 0}}
        },
            false,
            seed);
        CheckPair(
            {
                {{2, 2, 0}, {3, 3, 1}, {4, 0, 1}}
        },
            false,
            seed);
    }
    CheckNeighbors();
    CheckSurfaces();
    CheckDeletion();
#if defined(TS_HAS_MODIFIER)
    CheckStack();
#endif
    return 0;
}
