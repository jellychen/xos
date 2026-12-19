/**
 * @file knife-plane-test.cc
 * @brief Exercises infinite sections, cap contours, contact rejection and exact rollback.
 */

#include "doctor-fixtures.h"
#include "surface-state.h"
#include "surface-topology.h"

#include <surface/doctor/doctor.h>
#include <surface/operator/face/knife.h>

#include <array>
#include <cmath>
#include <cstdio>
#include <exception>
#include <iostream>
#include <limits>
#include <string_view>
#include <vector>

namespace {

using namespace XOS::TS;
using namespace XOS::TS::Surface;
using namespace XOS::TS::Surface::FaceOps;
using namespace XOS::TS::Test;
using Vector = glm::dvec3;
constexpr std::array kSides{KnifeSide::BOTH, KnifeSide::POSITIVE, KnifeSide::NEGATIVE};

/**
 * @brief Verifies positive volume, oriented manifold connectivity and absence of contacts.
 * @param mesh Closed result.
 * @param volume Analytic expected solid volume.
 * @param characteristic Expected Euler characteristic, negative to skip.
 */
void CheckSolid(const Mesh& mesh, double volume, int characteristic = 2) {
    CheckTopology(mesh, 0, characteristic);
    RequireSurface(Doctor::Inspect(mesh).IsClean(), "Unclean solid after section");
    RequireSurface(
        std::abs(Solids::Volume(mesh) - volume) < 3.e-6 * volume, "Section volume drift");
}

/**
 * @brief Checks a box with a different affine chart per original face and custom labels.
 */
void CheckBox() {
    Mesh mesh;
    Solids::Box(mesh, {-1, -1, -1}, {1, 1, 1});
    LabelSurface(mesh, 57);
    auto       uv    = mesh.AddHalfedgeProperty<glm::vec2>("h:topo:uv");
    auto       owner = mesh.AddFaceProperty<int>("f:original");
    const auto chart = [](glm::vec3 p, int id) {
        return glm::vec2(p.x + .3f * p.z + id, p.y - p.z);
    };
    for (auto face : mesh.Faces()) {
        owner.Set(face, int(face.Index()) + 1);
        for (auto side : mesh.Halfedges(face)) {
            uv.Set(side, chart(ToGLM(mesh.ToVertexPosition(side)), owner[face]));
        }
    }
    const auto root  = mesh.MakeSnapshot();
    const auto state = SurfaceState(mesh);
    for (auto mode : kSides) {
        /*
         * A large tangent offset and a tiny normal must describe the same
         * infinite section as a unit vector at the center of the model.
         */
        RequireSurface(
            Knife::Bisect(mesh, {.25, 1.e12, -1.e12}, {1.e-200, 0, 0}, mode), "Box section failed");
        const bool both = mode == KnifeSide::BOTH;
        CheckSolid(mesh, both ? 8 : mode == KnifeSide::POSITIVE ? 3 : 5);
        RequireSurface(mesh.FacesCount() == (both ? 10 : 6), "Unnecessary subdivisions");
        uv    = mesh.GetHalfedgeProperty<glm::vec2>("h:topo:uv");
        owner = mesh.GetFaceProperty<int>("f:original");
        for (auto face : mesh.Faces()) {
            bool cap = true;
            for (auto v : mesh.Vertices(face)) {
                cap &= mesh.GetPosition(v)[0] == .25;
            }
            RequireSurface(owner[face] > 0 && owner[face] <= 6, "Missing face attribute");
            for (auto h : mesh.Halfedges(face)) {
                const auto p       = ToGLM(mesh.ToVertexPosition(h));
                const auto value   = uv[h];
                bool       matches = false;
                for (int id = 1; id <= 6; ++id) {
                    matches |=
                        (cap || id == owner[face]) && glm::length(chart(p, id) - value) < 2.e-5;
                }
                RequireSurface(matches, "Lost UV seam or cap chart");
            }
        }
        const auto result = mesh.MakeSnapshot();
        const auto after  = SurfaceState(mesh);
        RequireSurface(
            !Knife::Bisect(mesh, {.25, 0, 0}, {1, 0, 0}, mode) && mesh.SharesStateWith(*result),
            "Repeated section mutated its input");
        mesh = *root;
        RequireSurface(SurfaceState(mesh) == state && after != state, "Undo lost state");
        mesh = *result;
        RequireSurface(SurfaceState(mesh) == after, "Redo lost state");
        mesh = *root;
    }
    for (auto normal : {Vector(1, 1, 0), Vector(1, 1, -2), Vector(1, 1.e-20, 0)}) {
        auto half = root->MakeSnapshot();
        RequireSurface(Knife::Bisect(*half, {}, normal, KnifeSide::NEGATIVE), "Corner cut failed");
        CheckSolid(*half, 4);
    }
    RequireSurface(
        Knife::Bisect(mesh, {}, {1, 0, 0}, KnifeSide::NEGATIVE) &&
            Knife::Bisect(mesh, {}, {0, 1, 0}, KnifeSide::POSITIVE) &&
            Knife::Bisect(mesh, {}, {0, 0, 1}, KnifeSide::NEGATIVE),
        "Successive cuts failed");
    CheckSolid(mesh, 1);
}

/**
 * @brief Verifies separate shells, holes, nested material and sections along existing edges.
 */
void CheckHoles() {
    Mesh nested;
    Solids::Box(nested, {-3, -3, -3}, {3, 3, 3});
    Solids::Box(nested, {-2, -2, -2}, {2, 2, 2}, true, true, true);
    Solids::Box(nested, {-1, -1, -1}, {1, 1, 1});
    CheckSolid(nested, 160, 6);
    RequireSurface(Knife::Bisect(nested, {}, {0, 0, 1}, KnifeSide::POSITIVE), "Nested cap failed");
    CheckSolid(nested, 80, 4);
    RequireSurface(nested.FacesCount() == 18, "Annular cap should use two simple polygons");

    Mesh holes;
    Solids::Box(holes, {-4, -3, -2}, {4, 3, 2});
    for (int x : {-2, 2}) {
        Solids::Box(holes, {float(x - 1), -1, -1}, {float(x + 1), 1, 1}, true, true, true);
    }
    RequireSurface(Knife::Bisect(holes, {}, {0, 0, 1}, KnifeSide::NEGATIVE), "Two holes failed");
    CheckSolid(holes, 88);

    Mesh islands;
    Solids::Box(islands, {-3, -1, -1}, {-1, 1, 1});
    Solids::Box(islands, {1, -1, -1}, {3, 1, 1});
    auto both = islands.MakeSnapshot();
    RequireSurface(Knife::Bisect(*both, {}, {0, 1, 0}, KnifeSide::NEGATIVE), "Island caps failed");
    CheckSolid(*both, 8, 4);
    RequireSurface(
        Knife::Bisect(islands, {}, {1, 0, 0}, KnifeSide::POSITIVE), "Whole island missed");
    CheckSolid(islands, 8);

    auto         torus  = MakeSample(SampleKind::TORUS, 32, 16, false, 0);
    const double volume = Solids::Volume(*torus);
    RequireSurface(
        Knife::Bisect(*torus, {}, {0, 0, 1}, KnifeSide::POSITIVE, 1.e-7),
        "Existing rings did not become cap boundaries");
    CheckSolid(*torus, .5 * volume, 0);
}

/**
 * @brief Tests infinite extent, translation invariance, warped faces and no-op reporting.
 */
void CheckInfinitePlane() {
    Mesh mesh;
    Solids::Box(mesh, {-2, -2, -2}, {2, 2, 2});
    LabelSurface(mesh, 39);
    auto         near = mesh.MakeSnapshot();
    auto         far  = mesh.MakeSnapshot();
    const Vector tangent(1.e150, 1, -1.e150);
    RequireSurface(
        Knife::CutPlane(*near, {0, 1, 0}, {1, 1, 1}) == PlaneCutStatus::CUT &&
            Knife::CutPlane(*far, tangent, {1.e200, 1.e200, 1.e200}) == PlaneCutStatus::CUT &&
            SurfaceState(*near) == SurfaceState(*far),
        "A distant point changed an infinite section");
    CheckSolid(*far, 64);
    const auto saved = far->MakeSnapshot();
    RequireSurface(
        Knife::CutPlane(*far, tangent, {1, 1, 1}) == PlaneCutStatus::UNCHANGED &&
            Knife::CutPlane(*far, {0, 0, 2}, {0, 0, 1}) == PlaneCutStatus::UNCHANGED &&
            Knife::CutPlane(*far, {0, 0, 9}, {0, 0, 1}) == PlaneCutStatus::UNCHANGED &&
            Knife::CutPlane(*far, {}, {}) == PlaneCutStatus::INVALID_INPUT &&
            far->SharesStateWith(*saved),
        "No-op or invalid plane updated the version");

    Mesh translated;
    Solids::Box(translated, {9999984, -2, -2}, {10000016, 2, 2});
    RequireSurface(
        Knife::CutPlane(translated, {10000015, 0, 0}, {1, 0, 0}, KnifeSide::POSITIVE) ==
            PlaneCutStatus::CUT,
        "Cut one storage unit from a distant corner was lost");
    CheckSolid(translated, 16);

    auto thin = mesh.MakeSnapshot();
    RequireSurface(
        Knife::CutPlane(*thin, {1.9999, 0, 0}, {1, 0, 0}, KnifeSide::POSITIVE) ==
            PlaneCutStatus::CUT,
        "Thin but representable section lost");
    CheckSolid(*thin, 16. * (2. - double(Scalar(1.9999))));

    /*
     * Rounding a new intersection onto the original corner would produce
     * a collapsed edge. The section must still split the opposite faces.
     */
    auto grazing = mesh.MakeSnapshot();
    RequireSurface(
        Knife::CutPlane(*grazing, {0, 0, 1.e-10}, {1, 1, 0.000000001}) == PlaneCutStatus::CUT,
        "Near-corner plane was lost");
    CheckSolid(*grazing, 64);

    /*
     * Only the top face is folded. The stored diagonal, not an averaged
     * supporting plane, determines the third section point on that face.
     */
    mesh.SetPosition(Vertex(6), Point(2, 2, 3));
    auto folded = mesh.MakeSnapshot();
    RequireSurface(Knife::Bisect(*folded, {.25, 0, 0}, {1, 0, 0}), "Warped plane failed");
    CheckTopology(*folded, 0, 2);
    RequireSurface(
        Doctor::Inspect(*folded).IsClean() && folded->VerticesCount() == 13,
        "Section missed the fold");
    const std::array wire{glm::vec3(.25, -3, 4), glm::vec3(.25, 3, 4)};
    RequireSurface(
        Knife::Project(mesh, wire, {0, 0, -1}) && Doctor::Inspect(mesh).IsClean(),
        "Projection did not follow the modeled diagonal");
    CheckTopology(mesh, 0, 2);
}

/**
 * @brief Checks that bad arguments and invalid solids never publish partial edits.
 */
void CheckFailure() {
    Mesh mesh;
    Solids::Box(mesh);
    const auto   root = mesh.MakeSnapshot();
    const Vector origin(.5), normal(1, 0, 0);
    const auto   nan = std::numeric_limits<double>::quiet_NaN();
    RequireSurface(
        !Knife::Bisect(mesh, origin, {}) && !Knife::Bisect(mesh, {nan, 0, 0}, normal) &&
            !Knife::Bisect(mesh, origin, {0, nan, 1}) &&
            !Knife::Bisect(mesh, origin, normal, KnifeSide::BOTH, -1) &&
            !Knife::Bisect(mesh, {1, 0, 0}, normal) &&
            !Knife::Bisect(mesh, {3, 0, 0}, normal, KnifeSide::NEGATIVE) &&
            mesh.SharesStateWith(*root),
        "Invalid plane committed");
    Solids::Box(mesh, {.25, .25, .25}, {2, 2, 2});
    RequireSurface(
        Knife::Bisect(mesh, origin, normal, KnifeSide::BOTH) && mesh.IsManifoldTopology(true) &&
            !Doctor::Inspect(mesh).intersections_.empty(),
        "The plane did not section both intersecting shells");

    auto       sheet    = MakeSample(SampleKind::SHEET, 9, 7, false, 0);
    const auto original = sheet->MakeSnapshot();
    RequireSurface(
        !Knife::Bisect(*sheet, origin, normal, KnifeSide::NEGATIVE) &&
            sheet->SharesStateWith(*original),
        "A sheet was treated as a solid");
    RequireSurface(Knife::Bisect(*sheet, origin, normal), "Sheet section failed");
    CheckTopology(*sheet, 1, 1);
}

/**
 * @brief Compares complementary volumes across a deterministic set of oblique sections.
 * @param count Number of generated cutting planes.
 */
void CheckSweep(unsigned count) {
    Mesh source;
    Solids::Box(source, {-1, -1, -1}, {1, 1, 1});
    double peak = 0;
    for (unsigned i = 0; i < count; ++i) {
        const Vector normal(std::cos(.73 * i), std::sin(.59 * i), .2 + std::cos(.31 * i));
        const Vector point(.31 * std::cos(i), .23 * std::sin(.63 * i), .19 * std::cos(.27 * i));
        double       volume = 0;
        for (const auto mode : kSides) {
            auto mesh = source.MakeSnapshot();
            RequireSurface(Knife::Bisect(*mesh, point, normal, mode), "Generated plane rejected");
            CheckTopology(*mesh, 0, 2);
            RequireSurface(Doctor::Inspect(*mesh).IsClean(), "Generated contact");
            if (mode != KnifeSide::BOTH) {
                volume += Solids::Volume(*mesh);
                for (auto v : mesh->Vertices()) {
                    const auto d = glm::dot(normal, Vector(ToGLM(mesh->GetPosition(v))) - point);
                    RequireSurface(
                        mode == KnifeSide::POSITIVE ? d >= -2.e-6 : d <= 2.e-6,
                        "Vertex retained on wrong side");
                }
            } else {
                CheckSolid(*mesh, 8);
            }
        }
        peak = std::max(peak, std::abs(volume - 8));
        RequireSurface(peak < 1.e-5, "Complementary volumes disagree");
    }
    std::printf("%u planes, maximum complementary volume error %.9g\n", count, peak);
}

/**
 * @brief Exercises true plane crossings over open and closed meshes, including exact vertex hits.
 * @param count Number of individually generated meshes.
 */
void CheckFamilies(unsigned count) {
    constexpr std::array kinds{
        SampleKind::TORUS, SampleKind::PRISM, SampleKind::TUBE, SampleKind::SHEET};
    double peak = 0;
    for (unsigned i = 0; i < count; ++i) {
        const auto   kind    = kinds[i % 4];
        const bool   solid   = kind == SampleKind::TORUS || kind == SampleKind::PRISM;
        const bool   sheet   = kind == SampleKind::SHEET;
        const auto   columns = 12 + (i * 7) % 17, rows = 6 + (i * 11) % 13;
        const auto   mesh     = MakeSample(kind, columns, rows, i % 3 == 1, i, i % 3 == 2);
        const auto   boundary = solid ? 0 : sheet ? 1 : 2;
        const auto   euler    = sheet ? 1 : kind == SampleKind::PRISM ? 2 : 0;
        const Vector normal(.31 * std::cos(.42 * i), .47 * std::sin(.77 * i), 1);
        const bool   vertex = (i / 4) % 3 == 0;
        Vector point = sheet ? Vector(.59, .51, 0) : Vector(.03, -.01, .11 * std::cos(.83 * i));
        if (vertex) {
            point = Vector(
                ToGLM(mesh->GetPosition(Vertex((rows / 2) * (columns + sheet) + columns / 2))));
        }
        const auto original = solid ? Solids::Volume(*mesh) : 0.;
        double     sum      = 0;
        for (const auto side : kSides) {
            if (!solid && side != KnifeSide::BOTH) {
                break;
            }
            auto       branch = mesh->MakeSnapshot();
            const auto status = Knife::CutPlane(*branch, point, normal, side);
            if (status != PlaneCutStatus::CUT) {
                std::fprintf(stderr, "Mesh %u, side %d, status %d\n", i, int(side), int(status));
                throw std::runtime_error("Family section rejected");
            }
            const auto repeated = branch->MakeSnapshot();
            RequireSurface(
                Knife::CutPlane(*repeated, point, normal, side) == PlaneCutStatus::UNCHANGED &&
                    repeated->SharesStateWith(*branch),
                "Repeating a plane changed a mesh version");
            CheckTopology(*branch, boundary, side == KnifeSide::BOTH ? euler : -1);
            const auto audit = Doctor::Inspect(*branch);
            if (!audit.IsCleanSurface()) {
                std::fprintf(
                    stderr,
                    "Mesh %u side %d, %zu regions, %zu degenerate faces, %zu edges\n",
                    i,
                    int(side),
                    audit.intersections_.size(),
                    audit.degenerate_faces_.size(),
                    audit.degenerate_edges_.size());
                throw std::runtime_error("Family section contact");
            }
            if (solid) {
                const auto volume = Solids::Volume(*branch);
                RequireSurface(volume > 0, "Family section reversed");
                if (side == KnifeSide::BOTH) {
                    peak = std::max(peak, std::abs(volume / original - 1));
                } else {
                    sum += volume;
                }
            }
        }
        if (solid) {
            peak = std::max(peak, std::abs(sum / original - 1));
            RequireSurface(peak < 5.e-6, "Family volume drift");
        }
    }
    std::printf("%u mixed meshes, maximum relative volume error %.9g\n", count, peak);
}

/**
 * @brief Replays independent section inputs and outputs oriented face loops in live slot order.
 */
void Reference() {
    unsigned vertices, faces, mode;
    Vector   point, normal;
    while (std::cin >> vertices >> faces >> mode >> point.x >> point.y >> point.z >> normal.x >>
           normal.y >> normal.z) {
        Mesh mesh;
        for (unsigned i = 0; i < vertices; ++i) {
            float x, y, z;
            std::cin >> x >> y >> z;
            mesh.AddVertex(x, y, z);
        }
        for (unsigned i = 0; i < faces; ++i) {
            unsigned count;
            std::cin >> count;
            std::vector<Vertex> ring;
            for (unsigned j = 0; j < count; ++j) {
                unsigned index;
                std::cin >> index;
                ring.emplace_back(index);
            }
            mesh.AddFace(ring);
        }
        if (!Knife::Bisect(mesh, point, normal, kSides.at(mode), 1.e-6)) {
            std::puts("rejected");
            continue;
        }
        CheckTopology(mesh, 0);
        RequireSurface(Doctor::Inspect(mesh).IsClean(), "Reference cut failed inspection");
        std::printf(
            "%zu %zu %zu %.12g",
            mesh.VerticesCount(),
            mesh.EdgesCount(),
            mesh.FacesCount(),
            Solids::Volume(mesh));
        std::vector<unsigned> indices(mesh.VerticesSize());
        unsigned              id = 0;
        for (auto v : mesh.Vertices()) {
            indices[v.Index()] = id++;
            const auto p       = mesh.GetPosition(v);
            std::printf(" %.9g %.9g %.9g", double(p[0]), double(p[1]), double(p[2]));
        }
        for (auto f : mesh.Faces()) {
            std::printf(" %zu", size_t(mesh.Valence(f)));
            for (auto v : mesh.Vertices(f)) {
                std::printf(" %u", indices[v.Index()]);
            }
        }
        std::puts("");
    }
}

}

/**
 * @brief Runs cap, precision, topology, attribute and rollback checks.
 * @param argc Argument count including the executable.
 * @param argv Optional reference or --stress mode.
 * @return Zero if every requested check passed.
 */
int main(int argc, char** argv) {
    try {
        const std::string_view mode = argc == 2 ? argv[1] : "";
        if (mode == "reference") {
            Reference();
            return 0;
        }
        CheckBox();
        CheckHoles();
        CheckInfinitePlane();
        CheckFailure();
        CheckFamilies(mode == "--stress" ? 4000 : 32);
        CheckSweep(mode == "--stress" ? 10000 : 128);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Plane cut failed: %s\n", error.what());
        return 1;
    }
}
