/**
 * @file mesh-array-test.cc
 * @brief Checks rigid arrays, seam correspondence, per-corner textures and COW history.
 */

#include "doctor-fixtures.h"
#include "surface-state.h"
#include "surface-topology.h"

#include <surface/algorithms/normals.h>
#include <surface/doctor/doctor.h>
#include <surface/modifier/mesh-array.h>
#include <surface/modifier/modifier-stack.h>
#include <surface/operator/deformation/solidify.h>
#include <surface/operator/face/weighted-subdivision.h>

#include <cmath>
#include <cstdio>
#include <exception>
#include <limits>
#include <numbers>
#include <string>
#include <string_view>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;

/**
 * @brief Creates the uncapped first segment of an annular prism.
 * @param mesh Empty surface.
 * @param count Number of equal segments in a full turn.
 * @param radius Inner radius.
 * @param width Radial wall thickness.
 * @param depth Positive height extending below the XY plane.
 */
void Segment(Mesh& mesh, unsigned count, double radius, double width, double depth) {
    const double angle = 2 * std::numbers::pi / count;
    Solids::Box(mesh, {0, 0, 0}, {1, 1, 1}, false, false);
    for (auto v : mesh.Vertices()) {
        const auto   p = mesh.GetPosition(v);
        const double r = radius + p[0] * width;
        mesh.SetPosition(
            v,
            Point(p[2] ? r * std::cos(angle) : r, p[2] ? r * std::sin(angle) : 0, -p[1] * depth));
    }
}

/**
 * @brief Generates the same four input families as the independent Blender scene.
 * @param seed Encodes dimensions, count, axis, direction and UV translation.
 * @param mesh Empty control mesh.
 * @return Parameters for this case.
 */
MeshArray Fixture(unsigned seed, Mesh& mesh) {
    const unsigned kind = seed % 4;
    const float w = 1 + seed / 4 % 5 / 8.f, d = 1 + seed / 8 % 7 / 16.f, h = 1 + seed / 12 / 16.f;
    MeshArray   array;
    array.count_ = 2 + seed / 12 % 5;
    if (kind == 0) {
        Solids::Box(mesh, {0, 0, 0}, {w, d, h});
        const unsigned axis          = seed / 4 % 3;
        const double   sign          = seed / 16 % 2 ? -1 : 1;
        array.offset_[axis]          = sign / 4;
        array.relative_offset_[axis] = sign;
    } else if (kind == 1) {
        const auto a = mesh.AddVertex(0, 0, 0), b = mesh.AddVertex(w, 0, 0);
        const auto c = mesh.AddVertex(w, d, 0), e = mesh.AddVertex(0, d, 0);
        RequireSurface(mesh.AddQuad(a, b, c, e).IsValid(), "Control panel creation");
        array.relative_offset_.x = 1;
        array.merge_             = true;
        array.require_closed_    = false;
    } else {
        array = MeshArray::Radial(4, {0, 0, 0});
        if (kind == 2) {
            Solids::Box(mesh, {3, 0, 0}, {3 + w, d, h});
        } else {
            Segment(mesh, 4, 3, w, d);
            array.merge_      = true;
            array.merge_ends_ = true;
        }
    }
    array.merge_distance_ = 1e-5;
    array.uv_offset_      = {(int(seed / 4 % 5) - 2) / 16., (int(seed / 20 % 5) - 2) / 16.};
    auto layer            = mesh.AddHalfedgeProperty<glm::vec2>("h:uv:atlas", glm::vec2(0));
    for (auto f : mesh.Faces()) {
        for (auto side : mesh.Halfedges(f)) {
            layer.Set(side, {(mesh.ToVertex(side).Index() + 1) / 16.f, (f.Index() + 1) / 16.f});
        }
    }
    return array;
}

/**
 * @brief Compares every occupied corner by source vertex, polygon and directed edge.
 * @param emit Write oriented polygons for the independent Blender comparison.
 */
void CheckFixtures(bool emit) {
    for (unsigned seed = 0; seed < 128; ++seed) {
        Mesh       source;
        const auto array = Fixture(seed, source);
        ArrayMap   map;
        auto       result = array.Preview(source, &map);
        RequireSurface(result && map.size() == array.count_, "Fixture rejected");
        const bool open = seed % 4 == 1;
        CheckTopology(*result, open ? 1 : 0, open ? 1 : seed % 4 == 3 ? 0 : 2 * int(array.count_));
        const auto input  = source.GetHalfedgeProperty<glm::vec2>("h:uv:atlas");
        const auto output = result->GetHalfedgeProperty<glm::vec2>("h:uv:atlas");
        for (size_t i = 0; i < map.size(); ++i) {
            const auto& copy = map[i];
            for (auto f : source.Faces()) {
                for (auto h : source.Halfedges(f)) {
                    const auto target = copy.halfedges_[h.Index()];
                    RequireSurface(
                        result->GetFace(target) == copy.faces_[f.Index()] &&
                            result->ToVertex(target) ==
                                copy.vertices_[source.ToVertex(h).Index()] &&
                            result->NextHalfedge(target) ==
                                copy.halfedges_[source.NextHalfedge(h).Index()] &&
                            output[target] == input[h] + glm::vec2(double(i) * array.uv_offset_),
                        "Incorrect corner lineage or UV shift");
                }
            }
        }
        if (!emit) {
            continue;
        }
        std::printf(
            "%zu %zu %zu\n",
            size_t(result->VerticesCount()),
            size_t(result->EdgesCount()),
            size_t(result->FacesCount()));
        for (auto f : result->Faces()) {
            for (auto h : result->Halfedges(f)) {
                const auto& p  = result->GetPosition(result->ToVertex(h));
                const auto  uv = output[h];
                std::printf(
                    " %.9g %.9g %.9g %.9g %.9g",
                    double(p[0]),
                    double(p[1]),
                    double(p[2]),
                    double(uv.x),
                    double(uv.y));
            }
            std::putchar('\n');
        }
    }
}

/**
 * @brief Tests a control sheet with a deleted face, three holes after repetition and UV seams.
 */
void CheckStack() {
    auto sheet = MakeSample(SampleKind::SHEET, 5, 4, false, 0);
    sheet->DeleteFace(Face(7));
    LabelSurface(*sheet, 7);
    auto uv     = sheet->AddVertexProperty<glm::vec2>("v:topo:uv", glm::vec2(0));
    auto native = sheet->AddVertexProperty<TexCoord>("v:tex", TexCoord(0));
    auto rest   = sheet->AddVertexProperty<Point>("v:sculpt:base", Point(0));
    for (auto v : sheet->Vertices()) {
        const auto p = sheet->GetPosition(v);
        uv.Set(v, {p[0], p[1]});
        native.Set(v, TexCoord(p[0], p[1]));
        rest.Set(v, p);
    }
    const auto parent = sheet->MakeSnapshot();
    const auto before = SurfaceState(*sheet);
    MeshArray  row{
         .count_           = 3,
         .relative_offset_ = {1, 0, 0},
         .uv_offset_       = {.25, 0},
         .merge_           = true,
         .require_closed_  = false
    };
    ArrayMap map;
    RequireSurface(
        row.Apply(*sheet, &map) && map.size() == 3 && !map[2].faces_[7].IsValid(),
        "Welded row dropped a gap");
    CheckTopology(*sheet, 4);
    RequireSurface(
        sheet->VerticesCount() == 80 && sheet->FacesCount() == 57 &&
            SurfaceState(*parent) == before,
        "Incorrect welded count or parent mutation");

    /*
     * Each shared geometric vertex keeps the earlier vertex value and both
     * independent incoming corner values, including native texture coordinates.
     */
    const auto texture  = sheet->GetHalfedgeProperty<glm::vec2>("h:topo:uv");
    const auto promoted = sheet->GetHalfedgeProperty<TexCoord>("h:tex");
    const auto previous = sheet->GetVertexProperty<Point>("v:sculpt:base");
    const auto sides    = sheet->GetHalfedgeProperty<uint32_t>("h:sample");
    const auto faces    = sheet->GetFaceProperty<uint32_t>("f:sample");
    RequireSurface(texture && promoted && previous, "Missing chart promotion");
    for (size_t i = 0; i < map.size(); ++i) {
        for (auto f : parent->Faces()) {
            RequireSurface(faces[f] == faces[map[i].faces_[f.Index()]], "Lost face tag");
            for (auto h : parent->Halfedges(f)) {
                const auto  target   = map[i].halfedges_[h.Index()];
                const auto  v        = sheet->ToVertex(target);
                const auto& p        = parent->GetPosition(parent->ToVertex(h));
                const auto  expected = glm::vec2(p[0] + float(i) / 4, p[1]);
                RequireSurface(
                    texture[target] == expected && promoted[target][0] == expected.x &&
                        promoted[target][1] == expected.y && sides[h] == sides[target] &&
                        previous[v][0] == sheet->GetPosition(v)[0],
                    "Lost seam UV or corner property");
            }
        }
    }
    const auto saved    = sheet->MakeSnapshot();
    const auto accepted = SurfaceState(*sheet);
    *sheet              = *parent;
    RequireSurface(
        SurfaceState(*sheet) == before && !sheet->HasHalfedgeProperty("h:tex"), "Array undo");
    *sheet = *saved;
    RequireSurface(SurfaceState(*sheet) == accepted, "Array redo");
    *sheet = *parent;

    ModifierStack stack;
    stack.Append(row);
    stack.Append(
        DeformationOps::Solidify{.front_ = .125f, .back_ = .125f, .even_thickness_ = true});
    auto solid = stack.Preview(*sheet);
    RequireSurface(
        solid && std::abs(Solids::Volume(*solid) - .7125) < 1e-6 &&
            Doctor::Inspect(*solid).IsClean(),
        "Array and shell volume");
    CheckTopology(*solid, 0);
    stack.Append([](auto& mesh) {
        return FaceOps::WeightedSubdivision::Apply(*mesh, {.levels_ = 1, .require_closed_ = true});
    });
    auto refined = stack.Preview(*sheet);
    RequireSurface(
        refined && Doctor::Inspect(*refined).IsClean() && refined->HasHalfedgeProperty("h:topo:uv"),
        "Refinement lost seams");
    CheckTopology(*refined, 0);
    RequireSurface(
        int64_t(refined->VerticesCount()) - int64_t(refined->EdgesCount()) +
                int64_t(refined->FacesCount()) ==
            -4,
        "Changed genus of the three-hole plate");

    row.relative_offset_.x = .75;
    RequireSurface(
        stack.Replace(0, row) && !stack.Apply(*sheet) && sheet->SharesStateWith(*parent) &&
            stack.Count() == 3,
        "Overlapping replacement escaped the stack");
    row.relative_offset_.x = 1;
    row.count_             = 4;
    RequireSurface(
        stack.Replace(0, row) && stack.Apply(*sheet) && stack.IsEmpty() &&
            Doctor::Inspect(*sheet).IsClean(),
        "Failed to resample four-hole plate");
    RequireSurface(
        int64_t(sheet->VerticesCount()) - int64_t(sheet->EdgesCount()) +
                int64_t(sheet->FacesCount()) ==
            -6,
        "Stale hole selection after count change");
}

/**
 * @brief Checks signed translations of corrugated mixed grids with tangential displacement.
 */
void CheckRows() {
    for (int axis = 0; axis < 3; ++axis) {
        for (int sign : {-1, 1}) {
            for (unsigned columns : {5u, 8u, 16u}) {
                auto      source = MakeSample(SampleKind::SHEET, columns, 4, false, 0, true);
                const int depth  = (axis + 2) % 3;
                for (auto v : source->Vertices()) {
                    const auto& p = source->GetPosition(v);
                    Point       q(0);
                    q[axis]           = p[0];
                    q[(axis + 1) % 3] = p[1];
                    q[depth]          = p[0] / 4 + ((p[0] > 0 && p[0] < 1) ? .125 : 0);
                    source->SetPosition(v, q);
                }
                MeshArray row;
                row.count_                 = 9;
                row.relative_offset_[axis] = sign;
                row.offset_[depth]         = sign * .25;
                row.merge_                 = true;
                row.require_closed_        = false;
                const auto result          = row.Preview(*source);
                RequireSurface(
                    result && result->VerticesCount() == 5 * (columns * row.count_ + 1) &&
                        result->FacesCount() == source->FacesCount() * row.count_,
                    "Incomplete corrugated row");
                CheckTopology(*result, 1, 1);
                const auto audit = Doctor::Inspect(*result);
                RequireSurface(
                    audit.IsCleanSurface() &&
                        audit.open_halfedges_.size() == 2 * (columns * row.count_ + 4),
                    "Invalid row boundary or contact");
            }
        }
    }
}

/**
 * @brief Exercises contacts outside a correctly welded main seam and scale-dependent defects.
 */
void CheckRowRefusals() {
    for (int kind = 0; kind < 3; ++kind) {
        Mesh source;
        auto row   = Fixture(1, source);
        row.count_ = 8;

        /*
         * The two accessory triangles are disjoint on the control patch.
         * Across a join, a tip touches an edge or two unmatched edges cross.
         * The final case has a valid local feature shorter than the global tolerance.
         */
        const auto triangle = [&](Point a, Point b, Point c) {
            const auto u = source.AddVertex(a);
            const auto v = source.AddVertex(b);
            const auto w = source.AddVertex(c);
            RequireSurface(source.AddTriangle(u, v, w).IsValid(), "Accessory triangle");
        };
        if (kind == 2) {
            triangle(Point(.5, 2, 0), Point(.5, 2, 5e-7f), Point(.75, 2, 0));
        } else {
            triangle(Point(1, 2, 0), Point(1, 4, 0), Point(.75, 3, 0));
            if (kind == 0) {
                triangle(Point(0, 3, 0), Point(.25, 2.5, 0), Point(.25, 3.5, 0));
            } else {
                triangle(Point(0, 3, -1), Point(0, 3, 1), Point(.25, 3, 0));
            }
        }
        const auto saved = source.MakeSnapshot();
        RequireSurface(Doctor::Inspect(source).IsCleanSurface(), "Invalid control patch");
        RequireSurface(
            !row.Apply(source) && source.SharesStateWith(*saved),
            "Welded row concealed a secondary contact or short edge");
    }
}

/**
 * @brief Verifies transactional refusals, including collisions beyond adjacent members.
 */
void CheckRefusals() {
    Mesh box;
    Solids::Box(box);
    LabelSurface(box, 5);
    const auto parent = box.MakeSnapshot();
    const auto state  = SurfaceState(box);
    ArrayMap   output(1);
    output[0].vertices_.push_back(Vertex(73));
    const auto reject = [&](const MeshArray& array) {
        RequireSurface(
            !array.Apply(box, &output) && box.SharesStateWith(*parent) &&
                SurfaceState(box) == state && output.size() == 1 &&
                output[0].vertices_.front() == Vertex(73),
            "Invalid array was published");
    };
    reject({.count_ = 0});
    reject({.count_ = 4, .offset_ = glm::dvec3(4194304, 0, 0)});
    reject({.offset_ = glm::dvec3(std::numeric_limits<double>::max(), 0, 0)});
    reject({.count_ = std::numeric_limits<size_t>::max()});
    reject({
        .count_ = 4, .offset_ = {2, 0, 0},
             .max_faces_ = 23
    });
    reject({
        .offset_ = {1, 0, 0}
    });
    reject({
        .offset_ = {1, 1, 1}
    });
    reject({
        .offset_ = {.5, 0, 0},
          .merge_ = true
    });
    reject({
        .offset_ = {std::numeric_limits<double>::infinity(), 0, 0}
    });
    reject({
        .offset_ = {2, 0, 0},
          .merge_distance_ = -1
    });
    reject({
        .axis_ = {0, 0, 0},
          .angle_ = 1
    });
    reject({
        .count_ = 3, .center_ = {3, 0, 0},
             .angle_ = std::numbers::pi
    });
    Mesh       panel;
    auto       row      = Fixture(1, panel);
    const auto saved    = panel.MakeSnapshot();
    row.merge_distance_ = 2;
    RequireSurface(!row.Apply(panel), "Ambiguous weld accepted");
    row.merge_distance_ = 1e-5;
    row.uv_offset_.x    = std::numeric_limits<double>::max();
    RequireSurface(!row.Apply(panel) && panel.SharesStateWith(*saved), "UV overflow published");
    row.uv_offset_ = {0, 0};
    row.merge_     = false;
    RequireSurface(!row.Apply(panel), "Coincident disconnected copies accepted");
    row.merge_          = true;
    row.require_closed_ = true;
    RequireSurface(!row.Apply(panel), "Open output passed a solid request");
    Mesh segment;
    auto ring        = Fixture(3, segment);
    ring.merge_ends_ = false;
    RequireSurface(!ring.Apply(segment), "Open seam passed as a closed ring");
}

/**
 * @brief Validates annular prism volumes and through-hole topology independently.
 * @param cases Number of varying wall sizes, segment counts and inner radii.
 */
void CheckRings(size_t cases) {
    for (size_t i = 0; i < cases; ++i) {
        const unsigned count  = 3 + i % 25;
        const double   radius = 1 + i / 25 % 127 / 64., width = .125 + i / 3175 % 53 / 64.,
                     depth = .25 + i % 131 / 64.;
        Mesh mesh;
        Segment(mesh, count, radius, width, depth);
        auto ring            = MeshArray::Radial(count, {0, 0, 0});
        ring.merge_          = true;
        ring.merge_ends_     = true;
        ring.merge_distance_ = 1e-5;
        RequireSurface(ring.Apply(mesh), "Valid radial weld rejected");
        CheckTopology(mesh, 0, 0);
        const double expected = .5 * count * std::sin(2 * std::numbers::pi / count) * width *
                                (2 * radius + width) * depth;
        RequireSurface(
            mesh.VerticesCount() == 4 * count && mesh.EdgesCount() == 8 * count &&
                mesh.FacesCount() == 4 * count && Doctor::Inspect(mesh).IsClean() &&
                std::abs(Solids::Volume(mesh) - expected) < expected * 1e-5,
            "Unexpected annular prism geometry");
    }
}

/**
 * @brief Audits disjoint translated cavity walls, oblique axes and coordinate overflow.
 */
void CheckTransforms() {
    Mesh source;
    Solids::Box(source);
    Solids::Box(source, {.25f, .25f, .25f}, {.75f, .75f, .75f}, true, true, true);
    VertexNormals(source);
    for (double step : {2., -2., 2.125, 2.1, 4096.}) {
        const MeshArray array{.count_ = 6, .offset_ = glm::dvec3(step, 0, 0)};
        auto            result = array.Preview(source);
        RequireSurface(result && Doctor::Inspect(*result).IsClean(), "Invalid repeated cavity");
        CheckTopology(*result, 0, 24);
        const auto normals = result->GetFaceProperty<Normal>("f:normal");
        for (auto f : result->Faces()) {
            RequireSurface(Dot(normals[f], normals[f]) > .999f, "Translated normal lost precision");
        }
        RequireSurface(
            std::abs(Solids::Volume(*result) - 5.25) < 1e-5, "Wrong nested shell volume");
    }
    MeshArray turn = MeshArray::Radial(8, {4, 4, 4}, {1, -1, 0});
    turn.offset_   = {.125, -.125, 0};
    auto spiral    = turn.Preview(source);
    RequireSurface(
        spiral && Doctor::Inspect(*spiral).IsClean() &&
            std::abs(Solids::Volume(*spiral) - 7) < 1e-5,
        "Oblique spiral volume mismatch");
    CheckTopology(*spiral, 0, 32);
    const auto original = MeshArray{.count_ = 1}.Preview(source);
    RequireSurface(original && original->SharesStateWith(source), "Identity copied mesh pages");
}

/**
 * @brief Exercises a rectangular grid as two orthogonal stack stages.
 */
void CheckGrid() {
    Mesh mesh;
    Solids::Box(mesh);
    VertexNormals(mesh);
    ModifierStack stack(true);
    stack.Append(MeshArray{
        .count_ = 4, .offset_ = {2, 0, 0}
    });
    stack.Append(MeshArray{
        .count_ = 5, .offset_ = {0, 2, 0}
    });
    RequireSurface(
        stack.Apply(mesh) && Doctor::Inspect(mesh).IsClean() && Solids::Volume(mesh) == 20,
        "Grid volume mismatch");
    CheckTopology(mesh, 0, 40);
    RequireSurface(!mesh.HasHalfedgeProperty("h:tex"), "Invented texture layer");
}

}

/**
 * @brief Runs standalone geometric checks or emits the independent comparison stream.
 * @param argc Argument count.
 * @param argv Optional number of annular cases or reference mode.
 * @return Zero after all requested checks succeed.
 */
int main(int argc, char** argv) {
    try {
        if (argc > 1 && std::string_view(argv[1]) == "--reference") {
            CheckFixtures(true);
            return 0;
        }
        const size_t count = argc > 1 ? std::stoul(argv[1]) : 1000;
        CheckFixtures(false);
        CheckStack();
        CheckRows();
        CheckRowRefusals();
        CheckRefusals();
        CheckGrid();
        CheckTransforms();
        CheckRings(count);
        std::printf("arrays=%zu verified welded rings, panels, grid and modifier history\n", count);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    return 0;
}
