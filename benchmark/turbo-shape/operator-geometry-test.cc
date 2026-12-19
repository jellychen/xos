/**
 * @file operator-geometry-test.cc
 * @brief Tests modeling intent against analytic solids independently of legacy output.
 */

#include "doctor-fixtures.h"
#include "surface-state.h"
#include "surface-topology.h"

#include <surface/doctor/doctor.h>
#include <surface/operator/deformation/op.h>
#include <surface/operator/deformation/op-substantialize-context.h>
#include <surface/operator/edge/op.h>
#include <surface/operator/edge/op-pullout-topo-builder.h>
#include <surface/operator/face/op.h>
#include <surface/operator/face/op-center-split-context.h>
#include <surface/operator/face/op-extrude-context.h>
#include <surface/scoped-recycler.h>

#include <array>
#include <cmath>
#include <cstdio>
#include <exception>
#include <string>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;

/**
 * @brief Reads coordinates in double precision for area and volume integration.
 * @param mesh Tested candidate.
 * @param v Live vertex.
 * @return Position in model units.
 */
glm::dvec3 Position(const Mesh& mesh, Vertex v) {
    const auto& p = mesh.GetPosition(v);
    return {p[0], p[1], p[2]};
}

/**
 * @brief Requires every polygon to cover part of the intended oriented box boundary.
 * @param mesh Model under test, possibly with additional coplanar cuts.
 * @param low Analytic lower bounds.
 * @param high Analytic upper bounds.
 */
void CheckBox(const Mesh& mesh, glm::dvec3 low, glm::dvec3 high) {
    CheckTopology(mesh, 0, 2);
    RequireSurface(Doctor::Inspect(mesh).IsClean(), "Invalid manifold or shell orientation");

    /*
     * Count all eight extremal corners. Every additional vertex must stay on
     * the intended boundary. The fixtures use exactly representable dimensions.
     */
    unsigned corners = 0;
    for (auto v : mesh.Vertices()) {
        const auto p    = Position(mesh, v);
        unsigned   mask = 0, boundary = 0;
        for (int i = 0; i < 3; ++i) {
            RequireSurface(low[i] <= p[i] && p[i] <= high[i], "Vertex outside analytic box");
            if (p[i] == high[i]) {
                mask |= 1u << i;
            }
            boundary += p[i] == low[i] || p[i] == high[i];
        }
        RequireSurface(boundary > 0, "Unexpected interior vertex");
        if (boundary == 3) {
            corners |= 1u << mask;
        }
    }
    RequireSurface(corners == 255, "Missing analytic corner");

    /*
     * A correct total volume alone can hide a hole and an overlapping patch.
     * Integrate the signed areas of all six walls separately about local origins.
     */
    std::array<double, 6> walls{};
    for (auto face : mesh.Faces()) {
        const auto origin = Position(mesh, mesh.ToVertex(mesh.GetHalfedge(face)));
        glm::dvec3 twiceArea(0);
        for (auto h : mesh.Halfedges(face)) {
            twiceArea += glm::cross(
                Position(mesh, mesh.FromVertex(h)) - origin,
                Position(mesh, mesh.ToVertex(h)) - origin);
        }
        unsigned axes = 0;
        for (int i = 0; i < 3; ++i) {
            if (twiceArea[i] == 0) {
                continue;
            }
            ++axes;
            const bool   positive = twiceArea[i] > 0;
            const double plane    = positive ? high[i] : low[i];
            for (auto v : mesh.Vertices(face)) {
                RequireSurface(Position(mesh, v)[i] == plane, "Face displaced or wound inward");
            }
            walls[2 * i + positive] += .5 * std::abs(twiceArea[i]);
        }
        RequireSurface(axes == 1, "Tilted or degenerate wall");
    }
    const auto span = high - low;
    for (int i = 0; i < 3; ++i) {
        const auto area = span[(i + 1) % 3] * span[(i + 2) % 3];
        RequireSurface(
            walls[2 * i] == area && walls[2 * i + 1] == area, "Incorrect independent wall area");
    }
    const double volume = span.x * span.y * span.z;
    RequireSurface(
        std::abs(Solids::Volume(mesh) - volume) <= 1e-9 * volume, "Incorrect analytic volume");
}

/**
 * @brief Checks directed texture lineage and exact recovery after a pair of reflections.
 * @param mesh Control box with per-corner labels.
 * @param axis Reflected coordinate.
 * @param low Original lower bounds.
 * @param high Original upper bounds.
 */
void CheckMirror(const std::shared_ptr<Mesh>& mesh, int axis, glm::dvec3 low, glm::dvec3 high) {
    auto               copy = mesh->MakeSnapshot();
    DeformationOps::OP edit(copy);
    const auto         reflect = [&] {
        if (axis == 0) {
            return edit.MirrorX();
        }
        return axis == 1 ? edit.MirrorY() : edit.MirrorZ();
    };
    const auto input = mesh->GetHalfedgeProperty<TexCoord>("h:tex");
    RequireSurface(reflect(), "Valid reflection rejected");
    const auto mapped = copy->GetHalfedgeProperty<TexCoord>("h:tex");
    RequireSurface(input && mapped, "Corner texture layer missing");
    for (auto h : mesh->Halfedges()) {
        const auto corner = mesh->NextHalfedge(h);
        RequireSurface(
            copy->ToVertex(corner) == mesh->ToVertex(h) &&
                copy->GetFace(corner) == mesh->GetFace(h) && mapped[corner] == input[h],
            "Texture moved across a reflected seam");
    }
    const double oldLow = low[axis];
    low[axis]           = -high[axis];
    high[axis]          = -oldLow;
    CheckBox(*copy, low, high);
    RequireSurface(reflect() && SurfaceState(*copy) == SurfaceState(*mesh), "Mirror involution");
    const auto restored = copy->GetHalfedgeProperty<TexCoord>("h:tex");
    for (auto h : mesh->Halfedges()) {
        RequireSurface(restored[h] == input[h], "Mirror did not restore texture bits");
    }
}

/**
 * @brief Verifies all-face atomicity, multi-face sessions, attribute layers and owner mismatch.
 */
void CheckSplitSession() {
    auto mesh = std::make_shared<Mesh>();
    Solids::Box(*mesh);
    auto uv    = mesh->AddVertexProperty<glm::vec2>("v:uv:paint");
    auto color = mesh->AddVertexProperty<glm::vec3>("v:topo:color");
    for (auto v : mesh->Vertices()) {
        const auto p = ToGLM(mesh->GetPosition(v));
        uv.Set(v, {p.x + p.z, p.y});
        color.Set(v, p);
    }
    const auto root    = mesh->MakeSnapshot();
    auto       context = std::make_shared<FaceOps::OPCenterSplitContext>(mesh);
    auto       other   = root->MakeSnapshot();
    RequireSurface(
        !FaceOps::OP(other).CenterSplit(Face(0), context) &&
            !FaceOps::OP(mesh).CenterSplit(Face{}, context) && context->Empty() &&
            mesh->SharesStateWith(*root) && other->SharesStateWith(*root),
        "Invalid center owner or handle changed a mesh");
    RequireSurface(
        FaceOps::OP(mesh).CenterSplit(context) && mesh->FacesCount() == 24 &&
            mesh->VerticesCount() == 14,
        "All-face split consumed its own new faces");
    uv    = mesh->GetVertexProperty<glm::vec2>("v:uv:paint");
    color = mesh->GetVertexProperty<glm::vec3>("v:topo:color");
    for (auto v : mesh->Vertices()) {
        const auto p = ToGLM(mesh->GetPosition(v));
        RequireSurface(
            uv[v] == glm::vec2(p.x + p.z, p.y) && color[v] == p,
            "Fan center attributes did not follow its coordinates");
    }
    RequireSurface(
        context->SetOffset(.125f) && std::abs(Solids::Volume(*mesh) - 1.25) < 1.e-8 &&
            Doctor::Inspect(*mesh).IsClean(),
        "Six face pyramids changed the wrong volume");
    mesh->GetVertexProperty<glm::vec2>("v:uv:paint").Set(Vertex(0), {3, 4});
    const auto painted = mesh->MakeSnapshot();
    RequireSurface(
        context->SetOffset(.25f) &&
            mesh->GetVertexProperty<glm::vec2>("v:uv:paint")[Vertex(0)] == glm::vec2(3, 4) &&
            painted->GetVertexProperty<glm::vec2>("v:uv:paint")[Vertex(0)] == glm::vec2(3, 4),
        "Center drag replaced a newer chart");

    *mesh   = *root;
    context = std::make_shared<FaceOps::OPCenterSplitContext>(mesh);
    RequireSurface(
        FaceOps::OP(mesh).CenterSplit(Face(0), context) && context->SetOffset(.125f) &&
            FaceOps::OP(mesh).CenterSplit(Face(5), context) &&
            std::abs(Solids::Volume(*mesh) - (1 + .25 / 3)) < 1.e-8 && context->SetOffset(-.25f) &&
            Doctor::Inspect(*mesh).IsClean(),
        "Appended face lost the session offset");
    const auto last = mesh->MakeSnapshot();
    RequireSurface(
        context->SetOffset(-.5f) && mesh->IsManifoldTopology(true) &&
            Doctor::Inspect(*last).IsClean() && !Doctor::Inspect(*mesh).intersections_.empty(),
        "Center contact was blocked or missed");

    /*
     * The U-shaped polygon has an exterior centroid. The fan remains a disk
     * even when some of its triangles overlap in the embedding.
     */
    mesh         = std::make_shared<Mesh>();
    const auto a = mesh->AddVertex(-2, 0, 0);
    const auto b = mesh->AddVertex(-1, 0, 0);
    const auto c = mesh->AddVertex(-1, 1, 0);
    RequireSurface(mesh->AddTriangle(a, b, c).IsValid(), "Invalid first face");
    std::vector<Vertex> loop;
    for (const auto p : std::array<glm::vec2, 8>{
             {{0, 0}, {3, 0}, {3, 3}, {2, 3}, {2, 1}, {1, 1}, {1, 3}, {0, 3}}
    }) {
        loop.push_back(mesh->AddVertex(p.x, p.y, 0));
    }
    const auto concave = mesh->AddFace(loop);
    const auto saved   = mesh->MakeSnapshot();
    context            = std::make_shared<FaceOps::OPCenterSplitContext>(mesh);
    RequireSurface(
        concave.IsValid() && Doctor::Inspect(*mesh).IsCleanSurface() &&
            FaceOps::OP(mesh).CenterSplit(concave, context) && !context->Empty() &&
            mesh->FacesCount() == 9 && mesh->IsManifoldTopology() &&
            !Doctor::Inspect(*mesh).IsCleanSurface(),
        "A concave fan lost its link or escaped the independent geometry diagnostic");
    *mesh   = *saved;
    context = std::make_shared<FaceOps::OPCenterSplitContext>(mesh);
    RequireSurface(
        FaceOps::OP(mesh).CenterSplit(context) && !context->Empty() && mesh->FacesCount() == 11 &&
            mesh->IsManifoldTopology() && !Doctor::Inspect(*mesh).IsCleanSurface() &&
            saved->FacesCount() == 2,
        "Batch center split failed to preserve every original face boundary");
}

/**
 * @brief Compares indexed drags with full inspection against a stationary, disjoint obstacle.
 */
void CheckIndexedCenter() {
    auto mesh = MakeSample(SampleKind::SHEET, 16, 16, false, 0);
    Solids::Box(*mesh, {.49f, .49f, .125f}, {.58f, .58f, .25f});
    LabelSurface(*mesh, 18);
    const Face   selected(8 * 16 + 8);
    const Vertex center(mesh->VerticesSize());
    auto         session = std::make_shared<FaceOps::OPCenterSplitContext>(mesh);
    RequireSurface(FaceOps::OP(mesh).CenterSplit(selected, session), "Indexed center split");
    const auto flat = mesh->MakeSnapshot();
    for (float z : {.0625f, .125f, .1875f, .375f, -.125f, .25f, 0.f}) {
        auto expected = flat->MakeSnapshot();
        expected->SetPosition(center, Point(.53125f, .53125f, z));
        RequireSurface(
            session->SetOffset(z) && SurfaceState(*mesh) == SurfaceState(*expected) &&
                mesh->IsManifoldTopology() &&
                Doctor::Inspect(*mesh).IsCleanSurface() == (z < .125f),
            "Center displacement or independent contact report disagreed");
    }
}

/**
 * @brief Verifies the public shell samples and the oriented rim of a private pullout.
 */
void CheckShellControls() {
    auto mesh = std::make_shared<Mesh>();
    Solids::Box(*mesh);
    DeformationOps::OPSubstantializeContext shell(mesh);
    for (auto v : mesh->Vertices()) {
        const auto p = ToGLM(mesh->GetPosition(v));
        if (p.z == 1) {
            shell.AddFrontVertex(v, p, {0, 0, 1});
        } else {
            shell.AddBackVertex(v, p, {0, 0, -1});
        }
    }
    RequireSurface(shell.TrySetOffsets(.25f, .125f), "Explicit shell samples failed");
    CheckBox(*mesh, {0, 0, -.125}, {1, 1, 1.25});
    const auto saved = mesh->MakeSnapshot();
    shell.AddBackVertex(Vertex{}, {0, 0, 0}, {0, 0, -1});
    RequireSurface(
        !shell.TrySetOffsets(.5f, .5f) && mesh->SharesStateWith(*saved),
        "Invalid back sample committed the front offset");

    mesh = std::make_shared<Mesh>();
    Solids::Box(*mesh, {0, 0, 0}, {1, 1, 1}, true, false);
    EdgeOps::OPPulloutHalfedgePreprocess rim(mesh);
    rim.Begin();
    for (auto edge : mesh->Edges()) {
        rim.AddEdge(edge);
    }
    rim.End();
    auto                          work = mesh->MakeSnapshot();
    EdgeOps::OPPulloutTopoBuilder builder(work);
    RequireSurface(
        !builder.Exec({}) && builder.Exec(rim.Partitions()) &&
            builder.NewInsertedVertices().size() == 4 && builder.NewInsertedFaces().size() == 4 &&
            builder.NewBorderEdges().size() == 4,
        "Pullout did not build one complete ring");
    for (auto v : builder.NewInsertedVertices()) {
        work->SetPosition(v, work->GetPosition(v) + Point(0, 0, .25f));
    }
    for (auto f : builder.NewInsertedFaces()) {
        RequireSurface(work->Available(f) && work->Valence(f) == 4, "Missing pullout quad");
    }
    for (auto e : builder.NewBorderEdges()) {
        RequireSurface(
            work->Available(e) && work->IsBoundary(e) &&
                work->GetPosition(work->GetVertex(e, 0))[2] == 1.25f &&
                work->GetPosition(work->GetVertex(e, 1))[2] == 1.25f,
            "Border query returned an old or interior edge");
    }
    CheckTopology(*work, 1, 1);
    RequireSurface(
        mesh->FacesCount() == 5 && Doctor::Inspect(*work).IsCleanSurface(),
        "Private pullout changed the source or folded");
}

/**
 * @brief Measures one pyramidal fan and verifies a rejected drag against its last valid version.
 * @param source Labeled box with per-corner UVs.
 * @param face Selected wall.
 * @param axis Wall normal axis.
 * @param span Dimensions of the complete box.
 * @param distance Positive pyramid height.
 */
void CheckCenter(const Mesh& source, Face face, int axis, glm::dvec3 span, float distance) {
    auto work    = source.MakeSnapshot();
    auto session = std::make_shared<FaceOps::OPCenterSplitContext>(work);
    RequireSurface(
        session->Empty() && !session->SetOffset(distance) &&
            FaceOps::OP(work).CenterSplit(face, session) && !session->Empty() &&
            work->FacesCount() == 9 && work->VerticesCount() == 9,
        "Missing center split");
    const auto original = source.GetHalfedgeProperty<TexCoord>("h:tex");
    const auto corners  = work->GetHalfedgeProperty<TexCoord>("h:tex");
    TexCoord   mean(0);
    for (auto h : source.Halfedges(face)) {
        mean += original[h];
    }
    for (auto h : source.Halfedges(face)) {
        const auto spoke = work->NextHalfedge(h);
        RequireSurface(
            corners[spoke] == mean / 4.f && corners[work->OppositeHalfedge(spoke)] == original[h],
            "Triangle fan changed a corner seam");
    }

    RequireSurface(
        session->SetOffset(distance) && session->Offset() == distance &&
            !session->SetOffset(distance),
        "Absolute displacement was not retained");
    CheckTopology(*work, 0, 2);
    const double area     = span[(axis + 1) % 3] * span[(axis + 2) % 3];
    const double expected = area * (span[axis] + distance / 3.);
    RequireSurface(
        Doctor::Inspect(*work).IsClean() &&
            std::abs(Solids::Volume(*work) - expected) <= 1.e-8 * expected,
        "Incorrect split volume");
    const auto good = work->MakeSnapshot();
    RequireSurface(
        session->SetOffset(-float(span[axis] * 1.125)) && work->IsManifoldTopology(true) &&
            !Doctor::Inspect(*work).intersections_.empty() && !session->SetOffset(NAN) &&
            !session->SetOffset(INFINITY) && session->SetOffset(distance) &&
            SurfaceState(*work) == SurfaceState(*good),
        "Incorrect center movement, diagnosis or recovery");

    *work       = source;
    auto branch = std::make_shared<FaceOps::OPCenterSplitContext>(work);
    RequireSurface(
        FaceOps::OP(work).CenterSplit(Face((face.Index() + 1) % 6), branch),
        "Could not reuse the center slot");
    const auto other = work->MakeSnapshot();
    RequireSurface(
        !session->SetOffset(distance * .5f) && !FaceOps::OP(work).CenterSplit(face, session) &&
            work->SharesStateWith(*other),
        "An undone split moved a new center");
    *work = *good;
    RequireSurface(
        session->SetOffset(0) && session->SetOffset(distance) &&
            SurfaceState(*work) == SurfaceState(*good),
        "Could not resume the original center drag");
}

/**
 * @brief Exercises three coordinate axes and all six signed extrusion directions.
 * @param seed Reproducible dimensions, world origin and edit parameters.
 */
void CheckCase(size_t seed) {
    const int    axis     = int(seed % 3);
    const bool   positive = seed / 3 % 2 == 0;
    const double scale    = std::ldexp(1., int(seed / 6 % 7) - 3);
    const auto   low =
        glm::dvec3(int(seed % 31) - 15, int(seed / 31 % 37) - 18, int(seed / 1147 % 89) - 44) *
        scale;
    const auto high =
        low +
        scale * glm::dvec3(1 + seed % 11 / 8., 1 + seed / 11 % 13 / 8., 1 + seed / 143 % 17 / 8.);
    auto mesh = std::make_shared<Mesh>();
    Solids::Box(*mesh, glm::vec3(low), glm::vec3(high));
    LabelSurface(*mesh, unsigned(seed));
    auto tex = mesh->AddHalfedgeProperty<TexCoord>("h:tex", TexCoord(0));
    for (auto h : mesh->Halfedges()) {
        tex.Set(h, TexCoord(h.Index() / 32.f, mesh->GetFace(h).Index() / 8.f));
    }
    const auto original = SurfaceState(*mesh);

    /*
     * Reserve slots for an unrelated enclosing edit. Reading any one of them
     * in the private cut or extrusion would reuse a live control handle.
     */
    const XOS::TS::Surface::Detail::ScopedRecycler enclosing;
    auto&                                          arena = RecyclerLocalArena::GetInstance();
    arena.AddVertex(Vertex(0));
    arena.AddEdge(Edge(0));
    arena.AddFace(Face(0));
    CheckMirror(mesh, axis, low, high);

    /*
     * The section changes topology only. Each new vertex must sit on the section
     * plane. The separate extrusion changes just one supporting plane.
     */
    auto      cut = mesh->MakeSnapshot();
    glm::vec3 normal(0);
    normal[axis]       = 1;
    const float middle = float((low[axis] + high[axis]) * .5);
    RequireSurface(
        EdgeOps::OP(cut).Cut(XOS::TS::Math3D::Plane(normal, middle)) &&
            cut->VerticesCount() == 12 && cut->EdgesCount() == 20 && cut->FacesCount() == 10,
        "Section counts");
    for (size_t i = 8; i < 12; ++i) {
        RequireSurface(Position(*cut, Vertex(i))[axis] == middle, "Section missed its plane");
    }
    CheckBox(*cut, low, high);

    constexpr unsigned kFaces[3][2] = {
        {4, 2},
        {1, 3},
        {0, 5}
    };
    const Face  face(kFaces[axis][positive]);
    auto        grown    = mesh->MakeSnapshot();
    auto        session  = std::make_shared<FaceOps::OPExtrudeContext>(grown);
    const float distance = float(scale * (1 + seed % 7) / 16.);
    CheckCenter(*mesh, face, axis, high - low, distance);
    RequireSurface(
        FaceOps::OP(grown).Extrude(&face, 1, session) &&
            grown->FacesCount() == mesh->FacesCount() + 4 && grown->IsManifoldTopology(true) &&
            session->SetOffset(distance, true),
        "Valid uniform extrusion rejected");
    auto end = high, start = low;
    if (positive) {
        end[axis] += distance;
    } else {
        start[axis] -= distance;
    }
    CheckBox(*grown, start, end);

    /*
     * Inward extrusion keeps the same incidence. The added side strips
     * overlap the original sides, which the explicit diagnosis must find.
     */
    const auto last = grown->MakeSnapshot();
    RequireSurface(
        session->SetOffset(-distance, true) && grown->IsManifoldSurface(true) &&
            Doctor::CheckSelfIntersections(*grown) == Doctor::IntersectionStatus::INTERSECTING,
        "Inward extrusion changed incidence or escaped diagnosis");
    *grown = *mesh;
    RequireSurface(
        !session->SetOffset(distance, true) && SurfaceState(*grown) == original &&
            SurfaceState(*mesh) == original,
        "Stale drag or parent mutation");
    *grown = *last;
    RequireSurface(SurfaceState(*grown) == SurfaceState(*last), "Extrusion redo lost state");
    RequireSurface(
        arena.ObtainVertex() == Vertex(0) && arena.ObtainEdge() == Edge(0) &&
            arena.ObtainFace() == Face(0) && !arena.HasVertices() && !arena.HasEdges() &&
            !arena.HasFaces(),
        "Nested edit exchanged slots with its caller");
}

}

/**
 * @brief Runs the independent geometric checks and reports the first reproducible seed.
 * @param argc Argument count.
 * @param argv Optional positive model count.
 * @return Nonzero on invalid geometry, a missed refusal or empty input.
 */
int main(int argc, char** argv) {
    const size_t count = argc > 1 ? std::stoul(argv[1]) : 252;
    for (size_t i = 0; i < count; ++i) {
        try {
            if (i == 0) {
                CheckSplitSession();
                CheckIndexedCenter();
                CheckShellControls();
            }
            CheckCase(i);
        } catch (const std::exception& error) {
            std::fprintf(stderr, "Analytic box %zu failed with %s\n", i, error.what());
            return 1;
        }
    }
    std::printf(
        "Verified %zu analytic boxes, sections, reflections, center splits and extrusions\n",
        count);
    return count == 0;
}
