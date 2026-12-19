/**
 * @file surface-intersections-test.cc
 * @brief Exercises contacts independently of manifold incidence and of the modeling operators.
 */

#include "surface-state.h"
#include "surface-topology.h"

#include <base/math/spatial/aabb/box-tree.h>
#include <surface/algorithms/contact-query.h>
#include <surface/algorithms/intersections.h>
#include <surface/doctor/doctor.h>
#include <surface/operator/edge/op.h>
#include <surface/operator/face/op.h>
#include <surface/operator/vertex/op.h>
#include <surface/scoped-recycler.h>

#if defined(TS_HAS_MODIFIER)
#include <surface/modifier/modifier-stack.h>
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <vector>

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
 * @brief Verifies every reported contact among long, disjoint angular intervals.
 * @details Coplanar duplicates and crossings are inserted in known sectors. Near
 * the projection pole, two triangles inside the empty center straddle both axes.
 */
void CheckSlenderContacts() {
    constexpr unsigned kSectors = 4096;
    constexpr double   kStep    = 2 * std::numbers::pi / kSectors;
    for (int axis = 0; axis < 3; ++axis) {
        Mesh mesh;
        using Pair = std::array<Face, 2>;
        std::vector<Pair> expected;

        /*
         * Rotate the test through XY, YZ and ZX and vary the scale. Independent
         * handles deliberately retain coincident geometry at the marked sectors.
         */
        const auto vertex = [&](double x, double y, double z) {
            const glm::dvec3 p = glm::dvec3(x + 2, y - 3, z) * std::ldexp(1., 8 * axis - 8);
            return mesh.AddVertex(p[axis], p[(axis + 1) % 3], p[(axis + 2) % 3]);
        };
        const auto sector = [&](double start, double height, bool cross) {
            const auto point = [&](double r, double angle, double z) {
                return vertex(r * std::cos(angle), r * std::sin(angle), z);
            };
            const auto a = point(1, start, cross ? -1 : height);
            const auto b = point(10, start, cross ? 1 : height);
            const auto c = point(10, start + kStep / 2, cross ? 1 : height);
            return mesh.AddTriangle(a, b, c);
        };
        for (unsigned i = 0; i < kSectors; ++i) {
            const double start = (i - .125) * kStep;
            const auto   face  = sector(start, 0, false);
            if (i % 128 == 0) {
                expected.push_back({face, sector(start, 0, false)});
            } else if (i % 128 == 1) {
                expected.push_back({face, sector(start, 0, true)});
            } else if (i % 128 == 2) {
                sector(start, 1. / 4096, false);
            }
        }
        const auto center = [&]() {
            const auto a = vertex(-.25, 0, 0), b = vertex(.25, .125, 0), c = vertex(.25, -.125, 0);
            return mesh.AddTriangle(a, b, c);
        };
        expected.push_back({center(), center()});

        const auto report = Doctor::Inspect(mesh);
        RequireSurface(
            report.manifold_ && report.complete_ && report.unresolved_faces_.empty() &&
                report.intersections_.size() == expected.size(),
            "Incomplete projected contact search");
        std::vector<Pair> actual;
        for (const auto& group : report.intersections_) {
            actual.insert(actual.end(), group.pairs_.begin(), group.pairs_.end());
        }
        std::sort(actual.begin(), actual.end());
        RequireSurface(
            actual == expected && !IsManifoldWithoutIntersections(mesh),
            "Projected bounds changed the intersecting face selection");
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
 * @brief Checks both tree layouts against all unordered pairs, including touching boxes.
 */
void CheckBoxPairs() {
    using XOS::TS::Detail::Bounds;
    using XOS::TS::Detail::BoxTree;
    using Pair = std::array<uint32_t, 2>;
    BoxTree tree;
    for (uint32_t count = 0; count <= 1031; count += count < 131 ? 1 : 100) {
        for (bool scattered : {false, true}) {
            std::vector<Bounds> boxes(count);
            for (uint32_t i = 0; i < count; ++i) {
                const double     x = scattered ? (i * 293u) % 607u : i;
                const glm::dvec3 p(x, i % 3, (i / 7) % 4);
                boxes[i] = {p, p + glm::dvec3(5, 1, 2)};
            }
            std::vector<Pair> expected;
            for (uint32_t i = 0; i < count; ++i) {
                for (uint32_t j = i + 1; j < count; ++j) {
                    bool hit = true;
                    for (int d = 0; d < 3; ++d) {
                        hit &= boxes[i].low_[d] <= boxes[j].high_[d] &&
                               boxes[j].low_[d] <= boxes[i].high_[d];
                    }
                    if (hit) {
                        expected.push_back({i, j});
                    }
                }
            }
            for (bool ordered : {true, false}) {
                if (ordered) {
                    tree.BuildForOverlap(boxes);
                } else {
                    tree.Build(boxes);
                }
                std::vector<Pair> actual;
                for (size_t i = 0; i < tree.PairQueryCount(); ++i) {
                    tree.OverlapPairs(
                        boxes, i, [&](uint32_t a, uint32_t b) { actual.push_back({a, b}); });
                }
                std::sort(actual.begin(), actual.end());
                RequireSurface(actual == expected, "Missing, reversed or repeated BVH pair");
                std::vector<uint32_t> indices;
                double                limit = 1;
                tree.Search(
                    limit,
                    [](const Bounds&) { return 0.; },
                    [&](uint32_t i) { indices.push_back(i); });
                std::sort(indices.begin(), indices.end());
                RequireSurface(indices.size() == count, "Incomplete box search");
                for (uint32_t i = 0; i < count; ++i) {
                    RequireSurface(indices[i] == i, "Lost primitive index in box search");
                }
            }
        }
    }
}

/**
 * @brief Compares fixed-degree emission with bounded traversal on clean and intersecting meshes.
 */
void CheckContactPaths() {
    using namespace XOS::TS::Surface::Detail;
    const auto compare = [](const Mesh& mesh, bool clean) {
        RequireSurface(mesh.IsManifoldSurface(true), "Invalid contact comparison topology");
        std::vector<FacePair> expected, actual;
        std::vector<Face>     skipped, unresolved;
        RequireSurface(
            ScanContacts(mesh, false, &expected, &skipped) == clean &&
                ScanContacts(mesh, true, &actual, &unresolved) == clean &&
                ScanContacts(mesh, true, nullptr, nullptr) == clean && skipped.empty() &&
                unresolved.empty() && expected == actual && clean == actual.empty(),
            "Unequal contact paths");
    };
    for (bool triangular : {true, false}) {
        auto mesh = MakeSample(SampleKind::TORUS, 41, 33, triangular, 42);
        compare(*mesh, true);
        auto moved = mesh->MakeSnapshot();
        moved->SetPosition(Vertex(19), moved->GetPosition(Vertex(803)));
        compare(*moved, false);
        auto       flat = mesh->MakeSnapshot();
        const auto edge = flat->GetHalfedge(Edge(0), 0);
        flat->SetPosition(flat->ToVertex(edge), flat->GetPosition(flat->FromVertex(edge)));
        RequireSurface(
            ValidPositionUpdate(*mesh, *mesh) && !ValidPositionUpdate(*mesh, *flat) &&
                !ValidPositionUpdate(*mesh, *moved),
            "Reused topology concealed a collapse or contact");
        if (!triangular) {
            /*
             * A six-sided face and two triangles keep the mean degree at
             * four. A count-only dispatch would skip part of the perimeter.
             */
            RequireSurface(mesh->RemoveEdge(Edge(10)), "Could not merge two quads");
            const auto h = mesh->GetHalfedge(Face(700));
            RequireSurface(
                mesh->InsertEdge(h, mesh->NextHalfedge(mesh->NextHalfedge(h))).IsValid(),
                "Could not split a quad");
            mesh->GarbageCollection();
            RequireSurface(mesh->HalfedgesCount() == 4 * mesh->FacesCount(), "Wrong mean degree");
            compare(*mesh, true);
        }
    }
}

/**
 * @brief Exercises the dense open-surface proof with broken representatives and loose wires.
 */
void CheckRims() {
    /*
     * A deleted isolated slot forces the general bounded traversal without
     * changing any live vertex, edge or face in the comparison version.
     */
    const auto check = [](const Mesh& mesh, bool expected) {
        const XOS::TS::Surface::Detail::ScopedRecycler scope;
        auto                                           reference = mesh.MakeSnapshot();
        reference->DeleteVertex(reference->AddVertex(0, 0, 0));
        RequireSurface(
            reference->VerticesSize() > reference->VerticesCount() &&
                reference->IsManifoldSurface() == expected &&
                mesh.IsManifoldSurface() == expected && !mesh.IsManifoldSurface(true),
            "Rim audit differs from the bounded inspection");
    };
    for (bool triangular : {false, true}) {
        auto source = MakeSample(SampleKind::SHEET, 53, 49, triangular, 217);
        CheckTopology(*source, 1, 1);
        check(*source, true);

        const Vertex corner(0);
        const auto   h     = source->GetHalfedge(corner);
        const auto   inner = source->CwRotatedHalfedge(h);
        RequireSurface(
            source->IsBoundary(h) && !source->IsBoundary(inner), "Incorrect sheet specimen");
        auto broken = source->MakeSnapshot();
        broken->SetHalfedge(corner, inner);
        check(*broken, false);
        broken = source->MakeSnapshot();
        broken->SetFace(h, Face(0));
        check(*broken, false);
        broken = source->MakeSnapshot();
        broken->SetPosition(corner, source->ToVertexPosition(h));
        check(*broken, false);

        /*
         * This disconnected two-sided wire has two distinct representatives
         * with reciprocal links. Both opposite sides are unoccupied.
         */
        auto       wire = source->MakeSnapshot();
        const auto a    = wire->AddVertex(10, 0, 0);
        const auto b    = wire->AddVertex(11, 0, 0);
        const auto side = wire->AddLooseEdge(a, b);
        const auto back = wire->OppositeHalfedge(side);
        wire->SetHalfedge(a, side);
        wire->SetHalfedge(b, back);
        wire->SetNextHalfedge(side, back);
        wire->SetNextHalfedge(back, side);
        check(*wire, false);

        auto holes = source->MakeSnapshot();
        holes->DeleteFace(Face(470));
        holes->DeleteFace(Face(1614));
        holes->GarbageCollection();
        CheckTopology(*holes, 3, -1);
        check(*holes, true);
        RequireSurface(source->IsManifoldSurface(), "A boundary edit escaped its branch");
    }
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
 * @brief Separates a legal crossing in the modifier stack from explicit geometric diagnosis.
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
    const auto preview = stack.Preview(*mesh);
    RequireSurface(
        preview && reached && stack.Count() == 2 && SurfaceState(*mesh) == input &&
            preview->IsManifoldTopology() && Doctor::Inspect(*preview).intersections_.size() == 1,
        "Stack lost a legal crossing or changed its input");
    const auto saved = mesh->MakeSnapshot();
    RequireSurface(
        stack.Apply(*mesh) && stack.IsEmpty() && SurfaceState(*mesh) == SurfaceState(*preview) &&
            SurfaceState(*saved) == input,
        "Baked output disagrees with its preview or changed the saved version");
    *mesh = *saved;
    RequireSurface(
        SurfaceState(*mesh) == input && Doctor::Inspect(*mesh).IsCleanSurface(),
        "Restoring the source did not remove the crossing");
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
    CheckBoxPairs();
    CheckContactPaths();
    CheckSlenderContacts();
    CheckNeighbors();
    CheckRims();
    CheckSurfaces();
    CheckDeletion();
#if defined(TS_HAS_MODIFIER)
    CheckStack();
#endif
    return 0;
}
