/**
 * @file crease-test.cc
 * @brief Verifies weighted cage edits, smooth compatibility, UV seams and exact rollback.
 */

#include "doctor-fixtures.h"
#include "surface-state.h"
#include "surface-topology.h"

#include <surface/algorithms/subdivision.h>
#include <surface/doctor/doctor.h>
#include <surface/operator/face/op.h>
#include <surface/operator/face/subdivision-stencils.h>
#include <surface/operator/face/weighted-subdivision.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <limits>
#include <vector>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Surface::FaceOps;
using namespace XOS::TS::Test;
using Edit = WeightedSubdivision;

/**
 * @brief Checks sharpness decay, fractional junction masks, face lineage and transaction safety.
 */
void CheckWeights() {
    Mesh cage;
    Solids::Box(cage);
    LabelSurface(cage, 10);
    const auto clean  = cage.MakeSnapshot();
    const auto bottom = std::array{Face(0), Face(0)};
    const auto corner = std::array{Vertex(6)};
    RequireSurface(Edit::SetRimSharpness(cage, bottom, 1.5f), "Bottom crease rejected");
    RequireSurface(Edit::SetSharpness(cage, corner, .5f), "Corner rejected");
    RequireSurface(cage.SharesGeometryWith(*clean), "Weight assignment changed geometry");

    /*
     * A unit box has the smooth corner mask (2/9, 2/9, 2/9).
     * The regular crease instead uses the cubic weights (1/8, 6/8, 1/8).
     */
    const auto saved   = cage.MakeSnapshot();
    const auto before  = SurfaceState(cage);
    const auto preview = Edit::Preview(cage);
    RequireSurface(preview && cage.SharesStateWith(*saved), "Preview touched its source");
    CheckTopology(*preview, 0, 2);
    const auto& a = preview->GetPosition(Vertex(0));
    const auto& b = preview->GetPosition(Vertex(6));
    RequireSurface(a == Point(.125f, .125f, 0), "Crease curve stencil");
    for (int axis = 0; axis < 3; ++axis) {
        RequireSurface(std::abs(b[axis] - 8. / 9.) < 1e-6, "Corner blend");
    }
    size_t     creases = 0;
    const auto weights = preview->GetEdgeProperty<Scalar>("e:crease");
    for (auto edge : preview->Edges()) {
        if (weights[edge] != 0) {
            ++creases;
            RequireSurface(weights[edge] == .5f, "Wrong sharpness lifetime");
            const auto& mid = preview->GetPosition(preview->GetVertex(edge, 0));
            RequireSurface(mid[2] == 0, "Rim drifted off plane");
        }
    }
    RequireSurface(creases == 8, "A radial edge inherited a crease");

    RequireSurface(Edit::Apply(cage, {.levels_ = 2, .max_faces_ = 96}), "Level budget");
    const auto redo  = cage.MakeSnapshot();
    const auto after = SurfaceState(cage);
    RequireSurface(Edit::Apply(*preview) && SurfaceState(*preview) == after, "Level composition");
    std::array<size_t, 6> labels{};
    for (auto face : cage.Faces()) {
        const auto label = cage.GetFaceProperty<uint32_t>("f:sample")[face] - 11u * 65537u;
        RequireSurface(label < labels.size(), "Lost parent face property");
        ++labels[label];
    }
    for (auto count : labels) {
        RequireSurface(count == 16, "Material patch changed size");
    }
    for (auto edge : cage.Edges()) {
        RequireSurface(cage.GetEdgeProperty<Scalar>("e:crease")[edge] == 0, "Expired crease");
    }
    for (auto v : cage.Vertices()) {
        RequireSurface(cage.GetVertexProperty<Scalar>("v:crease")[v] == 0, "Inherited pin");
    }
    cage = *saved;
    RequireSurface(SurfaceState(cage) == before && cage.SharesStateWith(*saved), "Undo");
    cage = *redo;
    RequireSurface(SurfaceState(cage) == after && cage.SharesStateWith(*redo), "Redo");

    Mesh permanent;
    Solids::Box(permanent);
    std::vector<Edge> all;
    for (auto edge : permanent.Edges()) {
        all.push_back(edge);
    }
    RequireSurface(
        Edit::SetSharpness(permanent, all, 10) && Edit::Apply(permanent, {.levels_ = 3}) &&
            std::abs(Solids::Volume(permanent) - 1) < 1e-12,
        "Permanent creases");
    for (auto v : clean->Vertices()) {
        RequireSurface(permanent.GetPosition(v) == clean->GetPosition(v), "Pinned corner moved");
    }
}

/**
 * @brief Tests a selected ring around a hole, all three contour rules and malformed selections.
 */
void CheckBoundaries() {
    auto              sheet = MakeSample(SampleKind::SHEET, 3, 3, false, 0);
    std::vector<Face> patch;
    for (auto f : sheet->Faces()) {
        if (f != Face(4)) {
            patch.push_back(f);
        }
    }
    patch.push_back(Face(0));
    RequireSurface(Edit::SetRimSharpness(*sheet, patch, 2), "Annulus selection");
    size_t count = 0;
    for (auto edge : sheet->Edges()) {
        count += sheet->GetEdgeProperty<Scalar>("e:crease")[edge] > 0;
    }
    RequireSurface(count == 16, "Internal patch edges or missing inner rim");

    const auto fixed   = Edit::Preview(*sheet, {.boundary_ = SubdivisionBoundary::FIXED});
    const auto corners = Edit::Preview(*sheet, {.boundary_ = SubdivisionBoundary::KEEP_CORNERS});
    const auto smooth  = Edit::Preview(*sheet);
    RequireSurface(fixed && corners && smooth, "Open interpolation");
    CheckTopology(*smooth, 1, 1);
    const auto p = sheet->GetPosition(Vertex(0));
    RequireSurface(
        fixed->GetPosition(Vertex(0)) == p && corners->GetPosition(Vertex(0)) == p &&
            smooth->GetPosition(Vertex(0)) != p,
        "Open corner policy");
    sheet->SetPosition(Vertex(1), Point(.333f, -.1f, 0));
    const auto curved = Edit::Preview(*sheet, {.boundary_ = SubdivisionBoundary::KEEP_CORNERS});
    const auto frozen = Edit::Preview(*sheet, {.boundary_ = SubdivisionBoundary::FIXED});
    RequireSurface(
        curved && frozen && curved->GetPosition(Vertex(1)) != frozen->GetPosition(Vertex(1)),
        "Fixed rim moved or smooth rim froze");

    const auto saved = sheet->MakeSnapshot();
    RequireSurface(
        !Edit::SetSharpness(*sheet, std::array{Edge(0), Edge()}, 3) &&
            !Edit::SetSharpness(*sheet, std::array{Vertex(0)}, -1) &&
            !Edit::SetSharpness(*sheet, std::array{Vertex(0)}, 11) &&
            !Edit::SetRimSharpness(*sheet, std::array{Face()}, 1) &&
            !Edit::Apply(*sheet, {.require_closed_ = true}) &&
            !Edit::Apply(*sheet, {.max_faces_ = 35}) && !Edit::Apply(*sheet, {.levels_ = 0}) &&
            !Edit::Apply(*sheet, {.levels_ = 1000}) && sheet->SharesStateWith(*saved),
        "Bad request caused a partial edit");
    sheet->GetEdgeProperty<Scalar>("e:crease")
        .Set(Edge(0), std::numeric_limits<Scalar>::infinity());
    const auto invalid = sheet->MakeSnapshot();
    RequireSurface(!Edit::Apply(*sheet) && sheet->SharesStateWith(*invalid), "Nonfinite weight");

    Mesh crossing;
    Solids::Box(crossing);
    Solids::Box(crossing, {.25f, .25f, .25f}, {1.25f, 1.25f, 1.25f});
    const auto prior = crossing.MakeSnapshot();
    RequireSurface(
        !Edit::Apply(crossing, {.inspect_geometry_ = true}) && crossing.SharesStateWith(*prior),
        "Explicit geometry diagnosis missed intersecting cages");
    RequireSurface(
        Edit::Apply(crossing) && crossing.IsManifoldTopology(true) && crossing.FacesCount() == 48 &&
            !Doctor::Inspect(crossing).intersections_.empty(),
        "Ordinary subdivision lost the two crossing shells");
}

/**
 * @brief Checks all rim representatives after direct planar subdivision of open meshes.
 */
void CheckOpenSubdivision() {
    for (unsigned i = 0; i < 128; ++i) {
        for (const auto kind : {SampleKind::SHEET, SampleKind::TUBE}) {
            auto mesh = MakeSample(kind, 5 + i % 6, 4 + i % 4, i % 3 == 1, i, i % 3 == 2);
            LabelSurface(*mesh, i);
            const auto     before   = mesh->MakeSnapshot();
            const auto     original = SurfaceState(*mesh);
            const auto     boundary = Doctor::Inspect(*mesh).open_halfedges_.size();
            const unsigned levels   = 1 + i % 2;
            RequireSurface(OP(mesh).CoplanarSubdivision(levels), "Planar refinement failed");
            const auto report = Doctor::Inspect(*mesh);
            RequireSurface(
                report.IsCleanSurface() && report.open_halfedges_.size() == (boundary << levels) &&
                    SurfaceState(*before) == original,
                "Planar refinement lost a boundary");
            const bool sheet = kind == SampleKind::SHEET;
            CheckTopology(*mesh, sheet ? 1 : 2, sheet ? 1 : 0);
        }
    }
}

/**
 * @brief Verifies every stored vertex and seam sample using an independently propagated scalar
 * field.
 * @param mode Zero for weighted, one for smooth, two for linear and three for coplanar.
 */
void CheckCharts(int mode) {
    auto                   mesh = MakeSample(SampleKind::PRISM, 5, 3, false, 129, true);
    std::vector<glm::vec2> field, charts;
    auto                   texture = mesh->AddHalfedgeProperty<TexCoord>("h:tex", TexCoord(0));
    auto                   points  = mesh->AddVertexProperty<TexCoord>("v:tex", TexCoord(0));
    for (auto vertex : mesh->Vertices()) {
        const auto i = vertex.Index();
        field.emplace_back(float(i * i % 17), float(i % 7) - 5);
        points.Set(vertex, TexCoord(field.back().x, field.back().y));
    }
    for (auto face : mesh->Faces()) {
        for (auto side : mesh->Halfedges(face)) {
            const auto chart =
                field[mesh->ToVertex(side).Index()] + glm::vec2(face.Index() * 32, 0);
            charts.push_back(chart);
            texture.Set(side, TexCoord(chart.x, chart.y));
        }
    }
    const auto original = mesh->MakeSnapshot();
    const auto invalid  = std::span<const glm::vec2>(charts).subspan(1);
    RequireSurface(
        !SetSubdivisionUV(*mesh, {field, invalid}) && mesh->SharesStateWith(*original),
        "Truncated chart changed the mesh");
    RequireSurface(SetSubdivisionUV(*mesh, {field, charts}), "Default UV assignment");
    if (mode != 0) {
        RequireSurface(SetSubdivisionUV(*mesh, {field, charts}, "light"), "Named UV assignment");
    } else {
        RequireSurface(Edit::SetRimSharpness(*mesh, std::array{Face(1)}, 1.25f), "Chart crease");
    }

    for (size_t level = 0; level < 2; ++level) {
        const auto parent = mesh->MakeSnapshot();
        if (mode == 0) {
            SubdivisionOptions options;
            if (level == 0) {
                options.uv_       = {field, charts};
                options.uv_layer_ = "light";
            }
            RequireSurface(Edit::Apply(*mesh, options), "UV preview");
        } else if (mode == 1) {
            RequireSurface(OP(mesh).CatmullClark(), "Legacy smooth");
        } else if (mode == 2) {
            LinearSubdivision(*mesh);
        } else {
            RequireSurface(OP(mesh).CoplanarSubdivision(), "Coplanar");
        }
        CheckTopology(*mesh, 0, 2);
        const auto controls = field;
        field.resize(mesh->VerticesCount());
        size_t center = parent->VerticesCount() + (mode == 3 ? 0 : parent->EdgesCount());
        for (auto edge : parent->Edges()) {
            const auto a = parent->GetVertex(edge, 0), b = parent->GetVertex(edge, 1);
            field[mesh->GetVertex(edge, 0).Index()] =
                (controls[a.Index()] + controls[b.Index()]) / 2.f;
        }
        for (auto face : parent->Faces()) {
            if (mode == 2 && parent->Valence(face) == 3) {
                continue;
            }
            glm::dvec2 sum(0);
            for (auto v : parent->Vertices(face)) {
                sum += glm::dvec2(controls[v.Index()]);
            }
            field.at(center++) = glm::vec2(sum / double(parent->Valence(face)));
        }
        const auto vertex  = mesh->GetVertexProperty<glm::vec2>("v:topo:uv");
        const auto vertex2 = mesh->GetVertexProperty<glm::vec2>("v:uv:light");
        const auto native  = mesh->GetVertexProperty<TexCoord>("v:tex");
        for (auto v : mesh->Vertices()) {
            const auto p        = native[v];
            const auto expected = field[v.Index()];
            RequireSurface(
                vertex[v] == expected && vertex2[v] == expected &&
                    glm::vec2(p[0], p[1]) == expected,
                "Vertex UV not barycentric");
        }

        /*
         * The offset is unique per source chart. A welded seam or a wrong child slot
         * violates the affine relation between a corner and its geometric vertex.
         */
        const auto          corner  = mesh->GetHalfedgeProperty<glm::vec2>("h:topo:uv");
        const auto          corner2 = mesh->GetHalfedgeProperty<glm::vec2>("h:uv:light");
        const auto          tex     = mesh->GetHalfedgeProperty<TexCoord>("h:tex");
        std::vector<size_t> seen(original->FacesCount());
        for (auto face : mesh->Faces()) {
            const auto id = size_t(corner[mesh->GetHalfedge(face)].x / 32);
            ++seen.at(id);
            for (auto side : mesh->Halfedges(face)) {
                const auto p        = corner[side];
                const auto q        = tex[side];
                const auto expected = field[mesh->ToVertex(side).Index()] + glm::vec2(id * 32, 0);
                RequireSurface(
                    p == corner2[side] && p == glm::vec2(q[0], q[1]) &&
                        glm::distance(p, expected) < .00015f,
                    "Wrong local UV or welded seam");
            }
        }
        for (auto f : original->Faces()) {
            const size_t degree   = original->Valence(f);
            const size_t expected = mode == 2 && degree == 3 ? 4 : degree;
            RequireSurface(seen[f.Index()] == expected * (level ? 4 : 1), "Lost UV island");
        }
    }
}

/**
 * @brief Compares all geometry and representative handles with the original smooth path.
 * @param mesh Live cage without sharpness or texture properties.
 * @param levels Number of uniform refinements.
 */
void CheckSmooth(const Mesh& mesh, int levels) {
    const auto smooth = Edit::Preview(mesh, {.levels_ = levels});
    auto       legacy = mesh.MakeSnapshot();
    for (int i = 0; i < levels; ++i) {
        CatmullClarkSubdivision(*legacy);
    }
    RequireSurface(
        smooth && smooth->VerticesCount() == legacy->VerticesCount() &&
            smooth->EdgesCount() == legacy->EdgesCount() &&
            smooth->FacesCount() == legacy->FacesCount(),
        "Geometry count mismatch");
    RequireSurface(
        !smooth->HasVertexProperty("v:tex") && !smooth->HasHalfedgeProperty("h:tex") &&
            !smooth->HasHalfedgeProperty("h:topo:uv") && !smooth->HasVertexProperty("v:topo:uv"),
        "Geometry-only edit allocated a chart");
    for (auto vertex : legacy->Vertices()) {
        const auto& a = legacy->GetPosition(vertex);
        const auto& b = smooth->GetPosition(vertex);
        RequireSurface(
            std::memcmp(a.data(), b.data(), 3 * sizeof(Scalar)) == 0 &&
                smooth->GetHalfedge(vertex) == legacy->GetHalfedge(vertex),
            "Smooth position or representative changed");
    }
    for (auto face : legacy->Faces()) {
        RequireSurface(
            smooth->GetHalfedge(face) == legacy->GetHalfedge(face), "Face order changed");
    }
    for (auto h : legacy->Halfedges()) {
        RequireSurface(
            smooth->ToVertex(h) == legacy->ToVertex(h) &&
                smooth->GetFace(h) == legacy->GetFace(h) &&
                smooth->NextHalfedge(h) == legacy->NextHalfedge(h) &&
                smooth->PrevHalfedge(h) == legacy->PrevHalfedge(h),
            "Child winding changed");
    }
}

/**
 * @brief Writes inputs and oriented output cycles for an isolated reference implementation.
 * @param file Open output stream.
 * @param source Weighted cage.
 * @param child Verified result.
 * @param options Refinement settings.
 */
void WriteCase(
    FILE*                     file,
    const Mesh&               source,
    const Mesh&               child,
    const SubdivisionOptions& options) {
    const auto writeMesh = [&](const Mesh& mesh) {
        std::fprintf(file, "%zu %zu\n", mesh.VerticesCount(), mesh.FacesCount());
        for (auto vertex : mesh.Vertices()) {
            const auto& p = mesh.GetPosition(vertex);
            std::fprintf(file, "%.9g %.9g %.9g\n", p[0], p[1], p[2]);
        }
        for (auto face : mesh.Faces()) {
            std::fprintf(file, "%zu", size_t(mesh.Valence(face)));
            for (auto v : mesh.Vertices(face)) {
                std::fprintf(file, " %u", unsigned(v.Index()));
            }
            std::fputc('\n', file);
        }
    };
    std::fprintf(file, "%d %d\n", options.levels_, int(options.boundary_));
    writeMesh(source);
    const auto e = source.GetEdgeProperty<Scalar>("e:crease");
    const auto v = source.GetVertexProperty<Scalar>("v:crease");
    std::fprintf(file, "%zu\n", source.EdgesCount());
    for (auto edge : source.Edges()) {
        std::fprintf(
            file,
            "%u %u %.9g\n",
            unsigned(source.GetVertex(edge, 0).Index()),
            unsigned(source.GetVertex(edge, 1).Index()),
            e[edge]);
    }
    for (auto vertex : source.Vertices()) {
        std::fprintf(file, "%.9g\n", v[vertex]);
    }
    writeMesh(child);
}

/**
 * @brief Exercises smooth cages and independent combinations of expiring creases and pins.
 * @param seed Reproducible model index.
 * @param stream Optional comparison stream.
 * @return True for accepted results, false for independently verified unsafe candidates.
 */
bool CheckCage(unsigned seed, FILE* stream) {
    const auto kind       = SampleKind(seed % 4);
    const int  boundaries = kind == SampleKind::SHEET ? 1 : kind == SampleKind::TUBE ? 2 : 0;
    const int  euler      = kind == SampleKind::SHEET ? 1 : kind == SampleKind::PRISM ? 2 : 0;
    auto       cage =
        MakeSample(kind, 5 + seed % 5, 4 + seed / 5 % 4, seed % 3 == 1, seed * 103, seed % 3 == 2);
    const int levels = 1 + int(seed / 4 % 2);
    CheckSmooth(*cage, levels);
    auto                             edges = cage->AddEdgeProperty<Scalar>("e:crease", 0);
    auto                             pins  = cage->AddVertexProperty<Scalar>("v:crease", 0);
    constexpr std::array<Scalar, 11> kWeights{0, 0, 0, 0, .125f, .5f, .875f, 1, 1.5f, 2.25f, 10};
    uint32_t                         state  = seed + 1;
    const auto                       sample = [&] {
        state = state * 1664525u + 1013904223u;
        return kWeights[(state >> 16) % kWeights.size()];
    };
    for (auto edge : cage->Edges()) {
        edges.Set(edge, sample());
    }
    for (auto vertex : cage->Vertices()) {
        if ((vertex.Index() + seed) % 5 == 0) {
            pins.Set(vertex, sample());
        }
    }
    const auto               before = cage->MakeSnapshot();
    const SubdivisionOptions options{
        .levels_   = levels,
        .boundary_ = seed / 8 % 2 ? SubdivisionBoundary::KEEP_CORNERS : SubdivisionBoundary::SMOOTH,
        .inspect_geometry_ = true};
    SubdivisionReport report;
    const auto        result = Edit::Preview(*cage, options, &report);
    RequireSurface(cage->SharesStateWith(*before), "Weighted preview mutated the source");
    if (!result) {
        /*
         * Reconstruct the raw candidate only inside this test. Every rejected level must
         * have a concrete diagnostic. Its complete raw result still goes to the isolated
         * comparison program, including levels that must never reach the active mesh.
         */
        RequireSurface(
            report.error_ == SubdivisionError::GEOMETRY && report.level_ > 0 &&
                report.level_ <= levels && (report.unresolved_faces_ || report.intersections_),
            "Unexpected refusal without a failing face");
        auto raw = cage;
        for (int i = 1; i <= levels; ++i) {
            size_t corners = 0;
            for (auto f : raw->Faces()) {
                corners += raw->Valence(f);
            }
            raw = Detail::RefineCage(*raw, options.boundary_, corners);
            if (i == report.level_) {
                const auto audit = Doctor::Inspect(*raw);
                RequireSurface(
                    audit.unresolved_faces_.size() == report.unresolved_faces_ &&
                        audit.intersections_.size() == report.intersections_,
                    "Rejection does not reproduce");
            }
        }
        RequireSurface(
            !Edit::Apply(*cage, options) && cage->SharesStateWith(*before),
            "Failed subdivision mutated the active cage");
        if (stream) {
            WriteCase(stream, *cage, *raw, options);
        }
        auto guarded           = options;
        guarded.prevent_folds_ = true;
        const auto safe        = Edit::Preview(*cage, guarded, &report);
        RequireSurface(
            safe && report.adjusted_levels_ && report.adjusted_vertices_ &&
                report.max_displacement_ > 0 && cage->SharesStateWith(*before),
            "Local fold prevention did not recover a safe candidate");
        const auto audit = Doctor::Inspect(*safe);
        RequireSurface(
            boundaries
                ? audit.complete_ && audit.intersections_.empty() && audit.unresolved_faces_.empty()
                : audit.IsClean(),
            "Adjusted surface failed verification");
        CheckTopology(*safe, boundaries, euler);
        return false;
    }
    RequireSurface(report.error_ == SubdivisionError::NONE, "Stale rejection");
    CheckTopology(*result, boundaries, euler);
    if (stream) {
        WriteCase(stream, *cage, *result, options);
    }
    return true;
}

}

/**
 * @brief Runs strict crease, chart and control-cage compatibility checks in release builds.
 * @param argc Number of arguments.
 * @param argv Optional model count and comparison file.
 * @return Nonzero on a failed invariant.
 */
int main(int argc, char** argv) {
    const auto count  = argc > 1 ? unsigned(std::strtoul(argv[1], nullptr, 10)) : 60u;
    FILE*      stream = argc > 2 ? std::fopen(argv[2], "w") : nullptr;
    if (!count || (argc > 2 && !stream)) {
        return 1;
    }
    unsigned seed = 0, accepted = 0;
    try {
        CheckWeights();
        CheckBoundaries();
        CheckOpenSubdivision();
        for (int mode = 0; mode < 4; ++mode) {
            CheckCharts(mode);
        }
        for (; seed < count; ++seed) {
            accepted += CheckCage(seed, stream);
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "case=%u %s\n", seed, error.what());
        if (stream) {
            std::fclose(stream);
        }
        return 1;
    }
    if (stream && std::fclose(stream)) {
        return 1;
    }
    std::printf(
        "smooth=%u weighted=%u unchanged=%u adjusted=%u uv_paths=4\n",
        count,
        count,
        accepted,
        count - accepted);
    return (count == 1000 && accepted != 983) || (count == 60 && accepted != 59);
}
