/**
 * @file mirror-test.cc
 * @brief Validates welded axes, transform clipping, region edits and control history.
 */

#include "doctor-fixtures.h"
#include "surface-state.h"
#include "surface-topology.h"

#include <surface/doctor/doctor.h>
#include <surface/modifier/mirror-editor.h>
#include <surface/modifier/mirror.h>
#include <surface/modifier/modifier-stack.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <exception>
#include <iostream>
#include <limits>
#include <set>
#include <string_view>
#include <vector>

namespace {
using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;

/**
 * @brief Checks every axis subset on a solid with removable joining faces.
 * @param count Number of parameterized solid controls.
 */
void CheckAxes(unsigned count) {
    for (unsigned i = 0; i < count; ++i) {
        const auto mask = i % 7 + 1;
        Mirror     op;
        op.axes_               = glm::bvec3(mask & 1, mask & 2, mask & 4);
        op.origin_             = glm::dvec3(i % 11, -int(i % 13), i % 9);
        op.merge_distance_     = i % 2 ? 0 : .001;
        op.require_closed_     = true;
        const auto      center = glm::vec3(op.origin_);
        const glm::vec3 size(1 + (i % 17) * .0625f, 1 + (i % 19) * .03125f, 1 + (i % 23) * .125f);
        Mesh            mesh;
        Solids::Box(mesh, center, center + size);
        const auto     source = mesh.MakeSnapshot();
        const unsigned nx = op.axes_.x ? 2 : 1, ny = op.axes_.y ? 2 : 1, nz = op.axes_.z ? 2 : 1;
        const auto     faces   = 2 * (nx * ny + ny * nz + nz * nx);
        auto           version = op.Preview(mesh);
        RequireSurface(version && mesh.SharesStateWith(*source), "Invalid or destructive mirror");
        CheckTopology(*version, 0, 2);
        RequireSurface(
            Doctor::Inspect(*version).IsClean() && version->FacesCount() == faces &&
                version->VerticesCount() == faces + 2 && version->EdgesCount() == 2 * faces,
            "Seam counts disagree");
        const double volume = double(size.x) * size.y * size.z * nx * ny * nz;
        RequireSurface(
            std::abs(Solids::Volume(*version) - volume) < 1.e-7 * volume, "Mirrored volume drift");
        std::set<std::array<Scalar, 3>> unique;
        for (auto v : version->Vertices()) {
            const auto p = version->GetPosition(v);
            RequireSurface(
                unique.insert({p[0], p[1], p[2]}).second, "Coincident vertices at mirror seam");
        }
        auto bisected = version->MakeSnapshot();
        op.bisect_    = op.axes_;
        op.flip_      = glm::bvec3(i % 2 != 0);
        RequireSurface(
            op.Apply(*bisected) && Doctor::Inspect(*bisected).IsClean() &&
                bisected->FacesCount() == faces &&
                std::abs(Solids::Volume(*bisected) - volume) < 1.e-7 * volume,
            "Repeated bisect on existing seam failed");
    }
    std::printf("%u mirror cages checked\n", count);
}

/**
 * @brief Checks seam pinning, disabled axes, strict merge distance and rollback.
 */
void CheckClipping() {
    Mesh mesh;
    for (const auto p : {Point(0, 0, 0), Point(1, 0, 0), Point(1, 1, 0), Point(0, 1, 0)}) {
        mesh.AddVertex(p);
    }
    mesh.AddQuad(Vertex(0), Vertex(1), Vertex(2), Vertex(3));
    Mirror op;
    op.axes_      = {true, true, false};
    op.clipping_  = true;
    const Point p = op.ClipPosition(Point(.5, -.1, 1), Point(-.25, .5, -2));
    RequireSurface(p[0] == 0 && p[1] == 0 && p[2] == -2, "Crossing or disabled axis incorrect");
    const auto q = op.ClipPosition(Point(.00075, .25, 0), Point(.25, .0001, 2));
    RequireSurface(q[0] == 0 && q[1] == Scalar(.0001), "Clipping did not use transform start");
    auto result = op.Preview(mesh);
    RequireSurface(
        result && result->VerticesCount() == 9 && result->FacesCount() == 4,
        "Shared axis intersection lost");
    CheckTopology(*result, 1, 1);
    op.axes_.y = false;
    const std::array ids{Vertex(0), Vertex(3)};
    const std::array target{Point(.25, .125, 0), Point(.25, 1.125, 0)};
    result = op.Edit(mesh, ids, target);
    RequireSurface(
        result && mesh.GetPosition(ids[0])[0] == 0 && mesh.GetPosition(ids[0])[1] == .125 &&
            result->VerticesCount() == 6,
        "Edit failed to slide the seam");
    op.clipping_ = false;
    result       = op.Edit(mesh, ids, target);
    RequireSurface(
        result && mesh.GetPosition(ids[0])[0] == .25 && result->VerticesCount() == 8,
        "Clipping remained active");
    CheckTopology(*result, 2, 2);
    op.clipping_ = true;
    const std::array cross{Point(-.5, 0, 0), Point(-.5, 1, 0)};
    result = op.Edit(mesh, ids, cross);
    RequireSurface(
        result && mesh.GetPosition(ids[0])[0] == 0 && result->VerticesCount() == 6,
        "Moved through an active seam");
    const auto       saved = mesh.MakeSnapshot();
    const std::array collapse{Point(0, 0, 0), Point(0, 0, 0)};
    RequireSurface(
        !op.Edit(mesh, ids, collapse) && mesh.SharesStateWith(*saved),
        "Collapsed control committed");
    op.clipping_ = false;
    const std::array single{Vertex(0)};
    const std::array move{Point(.25, 0, 0)};
    RequireSurface(
        !op.Edit(mesh, single, move) && mesh.SharesStateWith(*saved),
        "Point-only mirror contact accepted");
    op.merge_distance_ = std::numeric_limits<double>::quiet_NaN();
    RequireSurface(!op.Apply(mesh) && mesh.SharesStateWith(*saved), "Invalid tolerance committed");
}

/**
 * @brief Tests an inset followed by extrusion across the same selected seam.
 */
void CheckRegion() {
    Mesh cage;
    Solids::Box(cage, {0, -1, 0}, {1, 1, 1}, false, true);
    LabelSurface(cage, 12);
    Mirror mirror;
    mirror.axes_           = {false, false, true};
    mirror.clipping_       = true;
    mirror.require_closed_ = true;
    const std::array faces{Face(1)};
    const auto       before = cage.MakeSnapshot();
    const auto       state  = SurfaceState(cage);
    auto             inset  = mirror.Inset(cage, faces, .125);
    RequireSurface(
        inset && cage.FacesCount() == 8 && inset->FacesCount() == 16 &&
            Doctor::Inspect(*inset).IsClean(),
        "Shared inset failed");
    auto extruded = mirror.Extrude(cage, faces, Point(.5, 0, 0));
    RequireSurface(
        extruded && cage.FacesCount() == 11 && extruded->FacesCount() == 22 &&
            Doctor::Inspect(*extruded).IsClean(),
        "Shared extrusion failed");
    CheckTopology(*extruded, 0, 2);
    for (auto f : extruded->Faces()) {
        bool internal = true;
        for (auto v : extruded->Vertices(f)) {
            internal &= extruded->GetPosition(v)[2] == 0;
        }
        RequireSurface(!internal, "Internal mirror wall");
    }
    const auto after = cage.MakeSnapshot();
    const auto final = SurfaceState(cage);
    RequireSurface(
        !mirror.Inset(cage, faces, 100) && !mirror.Extrude(cage, faces, Point(0, 0, 0)) &&
            cage.SharesStateWith(*after),
        "Bad region edit committed");
    cage = *before;
    RequireSurface(SurfaceState(cage) == state, "Undo failed");
    cage = *after;
    RequireSurface(SurfaceState(cage) == final, "Redo failed");
    ModifierStack stack;
    stack.Append(mirror);
    const auto output = stack.Preview(cage);
    RequireSurface(
        output && SurfaceState(*output) == SurfaceState(*extruded) && stack.Apply(cage) &&
            SurfaceState(cage) == SurfaceState(*output),
        "Stack evaluated a different seam");
}

/**
 * @brief Checks a detached coplanar component, strict merge limit and invalid handles.
 */
void CheckSeamSafety() {
    Mesh source;
    Solids::Box(source, {1, 1, 1}, {2, 2, 2});
    const auto a = source.AddVertex(0, 0, 0), b = source.AddVertex(0, 1, 0),
               c = source.AddVertex(0, 0, 1);
    source.AddTriangle(a, b, c);
    Mirror     mirror;
    const auto saved = source.MakeSnapshot();
    RequireSurface(
        !mirror.Apply(source) && source.SharesStateWith(*saved),
        "Removed a disconnected sheet lying on the mirror");
    const std::array invalid{Vertex{}};
    const std::array target{Point(1, 1, 1)};
    RequireSurface(
        !mirror.Edit(source, invalid, target) && source.SharesStateWith(*saved),
        "Invalid handle committed");

    auto patch             = MakeSample(SampleKind::SHEET, 4, 3, false, 0);
    mirror.origin_.x       = -.03125;
    mirror.merge_distance_ = .0625;
    auto separate          = mirror.Preview(*patch);
    RequireSurface(
        separate && separate->VerticesCount() == 2 * patch->VerticesCount(),
        "Merged at the strict distance limit");
    mirror.merge_distance_ = .0626;
    auto welded            = mirror.Preview(*patch);
    RequireSurface(
        welded && welded->VerticesCount() == 2 * patch->VerticesCount() - 4,
        "Failed to weld a near seam");
    CheckTopology(*welded, 1, 1);
    mirror.axes_ = {false, false, false};
    RequireSurface(
        mirror.Apply(*patch) && patch->FacesCount() == 12,
        "Disabling every axis modified the cage");
}

/**
 * @brief Verifies that a split cap can still be inset and raised as one region.
 */
void CheckTriangleRegion() {
    Mesh mesh;
    Solids::Box(mesh, {0, -1, 0}, {1, 1, 1}, false, true);
    const auto cut = mesh.InsertEdge(Face(1), Vertex(1), Vertex(6));
    RequireSurface(cut.IsValid(), "Triangle control split");
    const std::array faces{mesh.GetFace(cut), mesh.GetFace(mesh.OppositeHalfedge(cut))};
    auto             uv = mesh.AddHalfedgeProperty<glm::vec2>("h:topo:uv");
    for (auto h : mesh.Halfedges()) {
        uv.Set(h, {float(h.Index()) / 64, .25f});
    }
    Mirror mirror;
    mirror.axes_           = {false, false, true};
    mirror.require_closed_ = true;
    mirror.clipping_       = true;
    mirror.flip_u_         = true;
    auto inset             = mirror.Inset(mesh, faces, .125);
    RequireSurface(
        inset && Doctor::Inspect(*inset).IsClean() && inset->FacesCount() == 18,
        "Two-face inset tore the seam");
    CheckTopology(*inset, 0, 2);
    auto raised = mirror.Extrude(mesh, faces, Point(.5, 0, 0));
    RequireSurface(
        raised && Doctor::Inspect(*raised).IsClean() && raised->FacesCount() == 24,
        "Two-face extrusion separated the control");
    CheckTopology(*raised, 0, 2);
    const auto chart = raised->GetHalfedgeProperty<glm::vec2>("h:topo:uv");
    size_t     seam  = 0;
    for (auto e : raised->Edges()) {
        auto h = raised->GetHalfedge(e, 0);
        if (raised->FromVertexPosition(h)[2] == 0 && raised->ToVertexPosition(h)[2] == 0) {
            const auto opposite = raised->PrevHalfedge(raised->OppositeHalfedge(h));
            RequireSurface(
                chart[h].x + chart[opposite].x == 1 && chart[h].y == .25f &&
                    chart[opposite].y == .25f,
                "Shared seam corner chart lost");
            ++seam;
        }
    }
    RequireSurface(seam == 8, "Unexpected seam edge count");
}

/**
 * @brief Emits a complete geometry record in live slot order.
 * @param mesh Control or independently inspected evaluated surface.
 */
void Emit(const Mesh& mesh) {
    RequireSurface(Doctor::Inspect(mesh).IsCleanSurface(), "Invalid comparison geometry");
    CheckTopology(mesh);
    std::vector<unsigned> id(mesh.VerticesSize());
    unsigned              next = 0;
    std::printf("%zu %zu %zu", mesh.VerticesCount(), mesh.EdgesCount(), mesh.FacesCount());
    for (auto v : mesh.Vertices()) {
        id[v.Index()] = next++;
        const auto p  = mesh.GetPosition(v);
        std::printf(" %.9g %.9g %.9g", double(p[0]), double(p[1]), double(p[2]));
    }
    for (auto f : mesh.Faces()) {
        std::printf(" %zu", size_t(mesh.Valence(f)));
        for (auto v : mesh.Vertices(f)) {
            std::printf(" %u", id[v.Index()]);
        }
    }
    std::puts("");
}

/**
 * @brief Replays inputs only. The independent verifier owns the expected output.
 * @param route Run through the opt-in editor for both active and disabled mirrors.
 */
void Reference(bool route) {
    unsigned n, f, mask, mode, selected, flip, clip, boundary;
    double   amount, x, y, z;
    while (std::cin >> n >> f >> mask >> mode >> selected >> flip >> clip >> boundary >> amount >>
           x >> y >> z) {
        auto   cage = std::make_shared<Mesh>();
        Mesh&  mesh = *cage;
        Mirror mirror;
        mirror.axes_     = {bool(mask & 1), bool(mask & 2), bool(mask & 4)};
        mirror.bisect_   = glm::bvec3(mode == 1);
        mirror.flip_     = glm::bvec3(flip != 0);
        mirror.clipping_ = clip;
        const Point offset(x, y, z);
        for (unsigned i = 0; i < n; ++i) {
            std::cin >> x >> y >> z;
            mesh.AddVertex(x, y, z);
        }
        for (unsigned i = 0; i < f; ++i) {
            unsigned count, index;
            std::cin >> count;
            std::vector<Vertex> ring;
            for (unsigned j = 0; j < count; ++j) {
                std::cin >> index;
                ring.emplace_back(index);
            }
            mesh.AddFace(ring);
        }
        const bool multi = mode == 6 || mode == 7;
        if (multi) {
            mode -= 3;
        }
        const std::array      controlFaces{Face(selected), Face(selected + 1)};
        const auto            selection = std::span(controlFaces).first(1 + multi);
        std::shared_ptr<Mesh> result;
        if (route) {
            MirrorEditor editor(cage);
            if (mask) {
                editor.SetMirror(mirror);
            }
            bool accepted = true;
            if (mode == 2) {
                const std::array vertices{Vertex(0), Vertex(3)};
                glm::mat4        matrix(1.F);
                matrix[3] = glm::vec4(ToGLM(offset), 1.F);
                accepted  = editor.Transform(vertices, matrix);
            }
            if (mode == 3 || mode == 5) {
                accepted = editor.Inset(selection, amount, boundary);
            }
            if (accepted && (mode == 4 || mode == 5)) {
                accepted = editor.Extrude(selection, glm::length(ToGLM(offset)));
            }
            if (accepted) {
                result = editor.Preview();
            }
        } else if (mode == 2) {
            const std::array vertices{Vertex(0), Vertex(3)};
            const std::array targets{
                mesh.GetPosition(vertices[0]) + offset, mesh.GetPosition(vertices[1]) + offset};
            result = mirror.Edit(mesh, vertices, targets);
        } else if (mode == 3 || mode == 5) {
            result = mirror.Inset(mesh, selection, amount, boundary);
            if (result && mode == 5) {
                result = mirror.Extrude(mesh, selection, offset);
            }
        } else if (mode == 4) {
            result = mirror.Extrude(mesh, selection, offset);
        } else {
            result = mirror.Preview(mesh);
        }
        Emit(mesh);
        if (result) {
            Emit(*result);
        } else {
            std::puts("rejected");
        }
    }
}

}

/**
 * @brief Runs edit and topology regression cases.
 * @param argc Argument count.
 * @param argv Optional reference or --stress mode.
 * @return Zero after all requested checks pass.
 */
int main(int argc, char** argv) {
    try {
        const std::string_view mode = argc == 2 ? argv[1] : "";
        if (mode == "reference" || mode == "editor-reference") {
            Reference(mode == "editor-reference");
            return 0;
        }
        CheckClipping();
        CheckRegion();
        CheckSeamSafety();
        CheckTriangleRegion();
        CheckAxes(mode == "--stress" ? 10000 : 56);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Mirror failure: %s\n", error.what());
        return 1;
    }
}
