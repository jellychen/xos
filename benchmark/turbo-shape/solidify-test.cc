/**
 * @file solidify-test.cc
 * @brief Tests shell geometry, incoming corner data, failure atomicity and undo.
 */

#include "doctor-fixtures.h"
#include "surface-state.h"
#include "surface-topology.h"

#include <surface/algorithms/normals.h>
#include <surface/doctor/doctor.h>
#include <surface/operator/deformation/op.h>
#include <surface/operator/deformation/op-substantialize-context.h>
#include <surface/operator/deformation/solidify.h>

#if defined(TS_HAS_MODIFIER)
#include <surface/modifier/modifier-stack.h>
#include <surface/modifier/symmetry.h>
#include <surface/operator/face/weighted-subdivision.h>
#endif

#include <cmath>
#include <cstdio>
#include <exception>
#include <limits>
#include <numbers>
#include <string>
#include <string_view>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Surface::DeformationOps;
using namespace XOS::TS::Test;

/**
 * @brief Checks opposite winding and independent layer coordinates on a closed cube.
 */
void CheckCavity() {
    auto mesh = std::make_shared<Mesh>();
    Solids::Box(*mesh);
    LabelSurface(*mesh, 11);
    VertexNormals(*mesh);
    auto        parent = mesh->MakeSnapshot();
    Solidify    shell{.front_ = .25f, .back_ = .125f, .even_thickness_ = true};
    SolidifyMap map;
    auto        result = shell.Preview(*mesh, &map);
    RequireSurface(
        result && map.walls_.empty() && Doctor::Inspect(*result).IsClean(),
        "Closed shell rejected");
    CheckTopology(*result, 0, 4);
    RequireSurface(
        std::abs(Solids::Volume(*result) - (1.5 * 1.5 * 1.5 - .75 * .75 * .75)) < 1e-6,
        "Incorrect cavity volume");
    const auto normals = result->GetFaceProperty<Normal>("f:normal");
    for (auto f : mesh->Faces()) {
        RequireSurface(
            Dot(normals[f], normals[map.back_faces_[f.Index()]]) < -.999f, "Stale back normal");
    }
    const auto saved = map.back_vertices_;
    shell.max_miter_ = 1.25;
    RequireSurface(!shell.Apply(*mesh, &map), "Excessive miter accepted");
    shell.max_miter_ = 8;
    for (auto thickness : {.5f, .75f}) {
        shell.back_       = thickness;
        const auto folded = shell.Preview(*mesh);
        RequireSurface(
            folded && folded->IsManifoldTopology(true) && !Doctor::Inspect(*folded).IsClean(),
            "Offset layer lost connectivity or escaped standalone diagnosis");
    }
    for (auto thickness : {-.1f, std::numeric_limits<float>::infinity()}) {
        shell.back_ = thickness;
        RequireSurface(!shell.Apply(*mesh, &map), "Invalid shell parameter accepted");
    }
    RequireSurface(
        !OP(mesh).Substantialize(nullptr, .1f, .1f) && mesh->SharesStateWith(*parent) &&
            saved == map.back_vertices_,
        "Rejected shell changed parent or map");
}

/**
 * @brief Checks translated plane equations and parallel evaluation on a larger patch.
 */
void CheckScale() {
    for (float origin : {4096.f, 16384.f, 100000.f}) {
        Mesh mesh;
        Solids::Box(mesh, glm::vec3(origin), glm::vec3(origin + 1));
        VertexNormals(mesh);
        const Solidify shell{.front_ = .25f, .back_ = .125f, .even_thickness_ = true};
        RequireSurface(shell.Apply(mesh), "Translated shell rejected");
        const auto normals = mesh.GetFaceProperty<Normal>("f:normal");
        for (auto f : mesh.Faces()) {
            RequireSurface(Dot(normals[f], normals[f]) > .999f, "Cancelled translated normal");
        }
        RequireSurface(
            std::abs(Solids::Volume(mesh) - 2.953125) < 1e-6, "Translated volume mismatch");
    }
    auto patch = MakeSample(SampleKind::SHEET, 80, 64, false, 0, true);
    for (bool even : {false, true}) {
        const Solidify shell{.front_ = .125f, .back_ = .25f, .even_thickness_ = even};
        auto           result = shell.Preview(*patch);
        RequireSurface(
            result && std::abs(Solids::Volume(*result) - .375) < 1e-6, "Large patch mismatch");
        CheckTopology(*result, 0, 2);
    }
}

/**
 * @brief Matches every copied property by endpoints, independently of face representatives.
 */
void CheckCharts() {
    auto mesh = MakeSample(SampleKind::SHEET, 5, 4, false, 0);
    mesh->DeleteFace(Face(7));
    LabelSurface(*mesh, 9);
    auto points  = mesh->AddVertexProperty<glm::vec2>("v:topo:uv", glm::vec2(0));
    auto corners = mesh->AddHalfedgeProperty<glm::vec2>("h:uv:light", glm::vec2(0));
    auto tex     = mesh->AddVertexProperty<TexCoord>("v:tex", TexCoord(0));
    for (auto v : mesh->Vertices()) {
        const auto& p = mesh->GetPosition(v);
        points.Set(v, {p[0], p[1]});
        tex.Set(v, TexCoord(p[0], p[1]));
    }
    for (auto h : mesh->Halfedges()) {
        corners.Set(h, {float(h.Index()), -float(h.Index())});
    }
    auto           parent = mesh->MakeSnapshot();
    const auto     before = SurfaceState(*parent);
    SolidifyMap    map;
    const Solidify shell{.front_ = .25f, .back_ = 0, .even_thickness_ = true};
    RequireSurface(shell.Apply(*mesh, &map), "Holed sheet rejected");
    RequireSurface(
        map.walls_.size() == 22 && !map.back_faces_[7].IsValid(), "Tombstone or rim mapping");
    CheckTopology(*mesh, 0, 0);
    RequireSurface(std::abs(Solids::Volume(*mesh) - .2375) < 1e-6, "Filled the interior hole");
    const auto vertices = mesh->GetVertexProperty<uint32_t>("v:sample");
    const auto edges    = mesh->GetEdgeProperty<uint32_t>("e:sample");
    const auto sides    = mesh->GetHalfedgeProperty<uint32_t>("h:sample");
    const auto faces    = mesh->GetFaceProperty<uint32_t>("f:sample");
    const auto light    = mesh->GetHalfedgeProperty<glm::vec2>("h:uv:light");
    const auto uv       = mesh->GetHalfedgeProperty<glm::vec2>("h:topo:uv");
    const auto native   = mesh->GetHalfedgeProperty<TexCoord>("h:tex");
    RequireSurface(uv && light && native, "Missing wall layer");
    for (auto f : parent->Faces()) {
        const auto back = map.back_faces_[f.Index()];
        RequireSurface(faces[f] == faces[back], "Back material mismatch");
        for (auto h : parent->Halfedges(f)) {
            const auto a = parent->FromVertex(h), b = parent->ToVertex(h);
            const auto copy     = map.back_vertices_[b.Index()];
            const auto reversed = mesh->FindHalfedge(copy, map.back_vertices_[a.Index()]);
            RequireSurface(
                reversed.IsValid() && mesh->GetFace(reversed) == back, "Reversed edge missing");
            const auto corner = mesh->PrevHalfedge(reversed);
            RequireSurface(
                vertices[b] == vertices[copy] &&
                    edges[parent->GetEdge(h)] == edges[mesh->GetEdge(reversed)] &&
                    sides[h] == sides[corner] && light[h] == light[corner] && uv[h] == uv[corner] &&
                    light[h].x == h.Index(),
                "Shifted corner, edge or vertex data");
        }
    }
    float u     = 0;
    int   loops = 0;
    for (auto [edge, face] : map.walls_) {
        auto        h   = mesh->GetHalfedge(face);
        const float end = uv[mesh->NextHalfedge(h)].x;
        RequireSurface(mesh->GetFace(edge) == face && end > u && end <= 1, "Broken wall seam");
        for (auto expected :
             {glm::vec2(u, 0), glm::vec2(end, 0), glm::vec2(end, 1), glm::vec2(u, 1)}) {
            RequireSurface(
                uv[h] == expected && light[h] == expected && native[h][0] == expected.x &&
                    native[h][1] == expected.y,
                "Wall chart mismatch");
            h = mesh->NextHalfedge(h);
        }
        loops += end == 1;
        u = end == 1 ? 0 : end;
    }
    RequireSurface(loops == 2 && u == 0, "Rim charts not independent");
    const auto saved = mesh->MakeSnapshot();
    const auto after = SurfaceState(*mesh);
    *mesh            = *parent;
    RequireSurface(
        SurfaceState(*mesh) == before && !mesh->HasHalfedgeProperty("h:topo:uv"), "UV undo failed");
    *mesh = *saved;
    RequireSurface(
        SurfaceState(*mesh) == after && mesh->HasHalfedgeProperty("h:topo:uv"), "UV redo failed");
#if defined(TS_HAS_MODIFIER)
    ModifierStack stack;
    stack.Append(shell);
    auto result = stack.Preview(*parent);
    RequireSurface(
        result && SurfaceState(*result) == after && SurfaceState(*parent) == before,
        "Modifier disagrees with apply");

    /*
     * Weld the four center edges, then thicken the two-hole sheet and refine it.
     * The independent wall charts must survive both the mirror and subdivision.
     */
    const Symmetry mirror{.require_closed_ = false, .flip_u_ = true};
    RequireSurface(stack.Insert(0, mirror), "Insert symmetry before shell");
    auto pair = stack.Preview(*parent);
    RequireSurface(
        pair && pair->FacesCount() == 112 && std::abs(Solids::Volume(*pair) - .475) < 1e-6,
        "Two-hole shell mismatch");
    stack.Append([](auto& work) {
        return FaceOps::WeightedSubdivision::Apply(*work, {.levels_ = 1, .require_closed_ = true});
    });
    auto refined = stack.Preview(*parent);
    RequireSurface(
        refined && refined->FacesCount() == 448 && Doctor::Inspect(*refined).IsClean(),
        "Refinement lost shell integrity");
    CheckTopology(*refined, 0);
    RequireSurface(
        int64_t(refined->VerticesCount()) - int64_t(refined->EdgesCount()) +
                int64_t(refined->FacesCount()) ==
            -2,
        "Lost through-hole");
    for (auto name : {"h:topo:uv", "h:uv:light"}) {
        const auto values = refined->GetHalfedgeProperty<glm::vec2>(name);
        RequireSurface(bool(values), "Missing refined chart");
        for (auto h : refined->Halfedges()) {
            RequireSurface(
                std::isfinite(values[h].x) && std::isfinite(values[h].y), "Invalid refined chart");
        }
    }
    auto edit = parent->MakeSnapshot();
    RequireSurface(
        stack.Replace(1, Solidify{.front_ = 0, .back_ = 0}) && !stack.Apply(*edit) &&
            edit->SharesStateWith(*parent) && stack.Count() == 3,
        "Invalid update lost stack");
    RequireSurface(
        stack.Replace(1, shell) && stack.Apply(*edit) && stack.IsEmpty() &&
            edit->FacesCount() == 448 && SurfaceState(*parent) == before,
        "Recovered stack lost original control");
#endif
}

/**
 * @brief Verifies that a failed drag never changes controls, geometry or history.
 */
void CheckEditing() {
    auto mesh = MakeSample(SampleKind::TUBE, 16, 5, false, 0);
    LabelSurface(*mesh, 3);
    auto        parent   = mesh->MakeSnapshot();
    const auto  original = SurfaceState(*mesh);
    const auto  context  = std::make_shared<OPSubstantializeContext>(mesh);
    const float nan      = std::numeric_limits<float>::quiet_NaN();
    OP          op(mesh);
    RequireSurface(
        !op.Substantialize(context, 0, 0) && !op.Substantialize(context, nan, 1) &&
            !OP(parent).Substantialize(context, .1f, .1f) && context->Empty() &&
            mesh->SharesStateWith(*parent),
        "Invalid creation changed controls");
    RequireSurface(op.Substantialize(context, .125f, 0), "Tube shell failed");
    const auto first   = mesh->MakeSnapshot();
    const auto initial = SurfaceState(*mesh);
    context->SetFrontVerticesOffset(0);
    RequireSurface(
        !context->TrySetOffsets(0, 0) && !context->TrySetOffsets(nan, 0) &&
            mesh->SharesStateWith(*first) && SurfaceState(*mesh) == initial,
        "Invalid drag published");
    RequireSurface(
        context->TrySetOffsets(.125f, 1.25f) && mesh->IsManifoldTopology(true) &&
            context->TrySetOffsets(0, .125f) && context->TrySetOffsets(.125f, 0) &&
            SurfaceState(*mesh) == initial,
        "Drag accumulated error");
    const auto latest = mesh->MakeSnapshot();
    *mesh             = *parent;
    RequireSurface(
        !context->TrySetOffsets(.1f, .1f) && SurfaceState(*mesh) == original,
        "Stale edit after undo");
    *mesh = *first;
    RequireSurface(!context->TrySetOffsets(.1f, .1f), "Obsolete snapshot accepted");
    *mesh = *latest;
    RequireSurface(
        context->TrySetOffsets(.1f, .1f) && Doctor::Inspect(*mesh).IsClean(), "Valid redo blocked");
    *mesh = *parent;
    RequireSurface(
        op.Substantialize(context, 0, .125f) && context->TrySetOffsets(.125f, 0) &&
            SurfaceState(*mesh) == initial,
        "Reused controls accumulated stale vertices");
}

/**
 * @brief Repeats full contact and volume checks independently after every planar edit.
 * @param count Number of drags over all coordinate axes, windings and rim layouts.
 */
void CheckFlatDrags(size_t count) {
    size_t completed = 0;
    for (unsigned i = 0; completed < count; ++i) {
        const unsigned width = 5 + i % 7, height = 4 + i / 7 % 4;
        const bool     hole = i % 4 == 0;
        auto           mesh = MakeSample(
            SampleKind::SHEET, width, height, !hole && i % 3 == 1, 0, !hole && i % 3 == 2);
        if (hole) {
            mesh->DeleteFace(Face(width + 2));
        }
        const auto  axis  = i / 4 % 3;
        const float scale = 1 + (i % 53) / 32.f;
        const float sign  = i / 12 % 2 ? -1.f : 1.f;
        for (auto v : mesh->Vertices()) {
            const auto point = mesh->GetPosition(v);
            Point      p(0);
            p[axis]           = float(int(i % 9) - 4);
            p[(axis + 1) % 3] = scale * point[0] + point[1] / 8;
            p[(axis + 2) % 3] = sign * point[1];
            mesh->SetPosition(v, p);
        }
        const double area    = scale * (1. - double(hole) / (width * height));
        auto         session = std::make_shared<OPSubstantializeContext>(mesh);
        RequireSurface(OP(mesh).Substantialize(session, .125f, 0), "Oriented planar sheet refused");
        const auto saved = mesh->MakeSnapshot();
        RequireSurface(
            session->TrySetOffsets(1e-10f, 0) && mesh->IsManifoldTopology(true) &&
                !Doctor::Inspect(*mesh).degenerate_edges_.empty() &&
                Doctor::Inspect(*saved).IsClean(),
            "Thin wall changed topology or escaped diagnosis");
        for (unsigned j = 0; j < 16 && completed < count; ++j, ++completed) {
            const float front = j % 3 ? float(1 + completed % 79) / 256 : 0;
            const float back  = j % 3 == 1 ? 0 : float(1 + completed % 101) / 256;
            RequireSurface(session->TrySetOffsets(front, back), "Safe planar drag refused");
            CheckTopology(*mesh, 0, hole ? 0 : 2);
            const double expected = area * (front + back);
            RequireSurface(
                Doctor::Inspect(*mesh).IsClean() &&
                    std::abs(Solids::Volume(*mesh) - expected) < expected * 5e-5,
                "Planar drag disagrees with full inspection");
        }
    }
}

/**
 * @brief Tests independent surfaces colliding only after the offset.
 */
void CheckCollisions() {
    Mesh mesh;
    for (auto z : {0.f, .25f}) {
        const auto a = mesh.AddVertex(0, 0, z), b = mesh.AddVertex(1, 0, z);
        const auto c = mesh.AddVertex(1, 1, z), d = mesh.AddVertex(0, 1, z);
        RequireSurface(mesh.AddQuad(a, b, c, d).IsValid(), "Sheet construction failed");
    }
    const auto parent = mesh.MakeSnapshot();
    Solidify   shell{.front_ = .125f, .back_ = .125f};
    for (auto front : {.125f, .2f}) {
        shell.front_     = front;
        const auto child = shell.Preview(mesh);
        RequireSurface(
            child && child->IsManifoldSurface(true) && mesh.SharesStateWith(*parent) &&
                Doctor::CheckSelfIntersections(*child) == Doctor::IntersectionStatus::INTERSECTING,
            "Touching shells lost closure or escaped the separate contact check");
        CheckTopology(*child, 0, 4);
    }
    shell.front_ = .0625f;
    RequireSurface(shell.Apply(mesh) && Doctor::Inspect(mesh).IsClean(), "Disjoint shells refused");
    CheckTopology(mesh, 0, 4);
}

/**
 * @brief Emits oriented rings for independent comparison against Blender's even offset.
 */
void WriteReference() {
    for (unsigned i = 0; i < 96; ++i) {
        Mesh        mesh;
        const auto  shape = i % 4;
        const float w = 1 + i / 4 / 16.f, d = 1 + i % 7 / 8.f, h = 1 + i % 5 / 4.f;
        if (shape) {
            Solids::Box(mesh, {0, 0, 0}, {w, d, h}, shape >= 2, shape == 3);
        } else {
            const auto a = mesh.AddVertex(0, 0, 0), b = mesh.AddVertex(w, 0, 0);
            const auto c = mesh.AddVertex(w, d, 0), e = mesh.AddVertex(0, d, 0);
            RequireSurface(mesh.AddQuad(a, b, c, e).IsValid(), "Reference sheet failed");
        }
        const float    thickness = (1 + i / 20) / 16.f;
        const float    front     = thickness * (i / 4 % 5) / 4;
        const Solidify shell{.front_ = front, .back_ = thickness - front, .even_thickness_ = true};
        RequireSurface(shell.Apply(mesh), "Reference shell rejected");
        CheckTopology(mesh, 0, shape == 3 ? 4 : shape == 1 ? 0 : 2);
        std::printf(
            "%zu %zu %zu\n",
            size_t(mesh.VerticesCount()),
            size_t(mesh.EdgesCount()),
            size_t(mesh.FacesCount()));
        for (auto face : mesh.Faces()) {
            for (auto v : mesh.Vertices(face)) {
                const auto& p = mesh.GetPosition(v);
                std::printf(" %.9g %.9g %.9g", double(p[0]), double(p[1]), double(p[2]));
            }
            std::putchar('\n');
        }
    }
}

/**
 * @brief Compares plane-fitted regular prisms and sheets with analytic volumes.
 * @param count Number of cases with varying topology, scale and offsets.
 */
void CheckVolumes(size_t count) {
    for (size_t i = 0; i < count; ++i) {
        const bool     tube  = i % 2;
        const unsigned n     = 3 + i / 2 % 17;
        const float    scale = 1 + float(i / 34 % 193) / 256;
        const float    front = float(1 + i % 13) / 256, back = float(1 + i % 11) / 256;
        auto           mesh = MakeSample(
            tube ? SampleKind::TUBE : SampleKind::SHEET,
            n,
            3 + i / 34 % 4,
            i % 3 == 0,
            0,
            i % 3 == 1);
        for (auto v : mesh->Vertices()) {
            mesh->SetPosition(v, mesh->GetPosition(v) * scale);
        }
        const Solidify shell{.front_ = front, .back_ = back, .even_thickness_ = true};
        auto           result = shell.Preview(*mesh);
        RequireSurface(
            result && !result->HasHalfedgeProperty("h:tex") && Doctor::Inspect(*result).IsClean(),
            "Invalid volume fixture");
        CheckTopology(*result, 0, tube ? 0 : 2);
        const auto angle = std::numbers::pi / n;
        const auto outer = scale + front / std::cos(angle), inner = scale - back / std::cos(angle);
        const auto expected =
            tube ? n * std::sin(2 * angle) * (outer * outer - inner * inner) * scale
                 : scale * scale * (front + back);
        RequireSurface(
            std::abs(Solids::Volume(*result) - expected) < expected * 3e-5,
            "Analytic volume mismatch");
    }
}

}

/**
 * @brief Runs the invariant tests with an optional extended volume sweep.
 * @param argc Argument count.
 * @param argv Optional analytic case count.
 * @return Nonzero if any invariant fails.
 */
int main(int argc, char** argv) {
    try {
        if (argc > 1 && std::string_view(argv[1]) == "--reference") {
            WriteReference();
            return 0;
        }
        const size_t count = argc > 1 ? std::stoul(argv[1]) : 1000;
        CheckCavity();
        CheckScale();
        CheckCharts();
        CheckEditing();
        CheckCollisions();
        CheckVolumes(count);
        CheckFlatDrags(count);
        std::printf(
            "solidify=%zu verified analytic volumes, planar drags and shell history\n", count);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    return 0;
}
