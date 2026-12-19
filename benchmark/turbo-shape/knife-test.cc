/**
 * @file knife-test.cc
 * @brief Verifies free and projected cutting on closed solids, open sheets and UV seams.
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
#include <numbers>
#include <string_view>
#include <vector>

namespace {

using namespace XOS::TS;
using namespace XOS::TS::Surface;
using namespace XOS::TS::Surface::FaceOps;
using namespace XOS::TS::Test;
using Path = std::vector<glm::vec3>;
const glm::vec3 kView(0, 0, -1);

/**
 * @brief Computes total surface area from oriented polygon loops.
 * @param mesh Checked planar faces.
 * @return Sum of absolute face areas in model units.
 */
double Area(const Mesh& mesh) {
    double sum = 0;
    for (auto face : mesh.Faces()) {
        glm::dvec3 area(0);
        for (auto h : mesh.Halfedges(face)) {
            area += glm::cross(
                glm::dvec3(ToGLM(mesh.FromVertexPosition(h))),
                glm::dvec3(ToGLM(mesh.ToVertexPosition(h))));
        }
        sum += .5 * glm::length(area);
    }
    return sum;
}

/**
 * @brief Cuts a labeled box and verifies geometry, topology, corner charts and rollback.
 * @param path Stroke projected along negative Z or placed directly on the top.
 * @param options Wire closure and depth policy.
 * @param freehand Use the on-surface stroke operation.
 * @param report Emit ordered measurements for the Blender comparison.
 * @param eye Optional perspective projection center.
 */
void Compare(
    Path              path,
    KnifeOptions      options,
    bool              freehand,
    bool              report,
    const glm::dvec3* eye = nullptr) {
    Mesh mesh;
    Solids::Box(mesh, {-1, -1, -1}, {1, 1, 1});
    LabelSurface(mesh, 37);
    auto       uv      = mesh.AddHalfedgeProperty<glm::vec2>("h:topo:uv");
    auto       faceTag = mesh.AddFaceProperty<int>("f:origin");
    const auto chart   = [](glm::vec3 p, int owner) {
        return glm::vec2(owner + p.x + .25f * p.z, p.y + .5f * p.z);
    };
    for (auto face : mesh.Faces()) {
        faceTag.Set(face, int(face.Index()) + 1);
        for (auto h : mesh.Halfedges(face)) {
            uv.Set(h, chart(ToGLM(mesh.ToVertexPosition(h)), faceTag[face]));
        }
    }
    auto texture = mesh.AddVertexProperty<glm::vec2>("v:topo:uv");
    auto color   = mesh.AddVertexProperty<glm::vec3>("v:topo:color");
    for (auto v : mesh.Vertices()) {
        const auto p = ToGLM(mesh.GetPosition(v));
        texture.Set(v, chart(p, 0));
        color.Set(v, p * .25f + .5f);
    }
    const auto root  = mesh.MakeSnapshot();
    const auto state = SurfaceState(mesh);
    if (freehand) {
        for (auto& p : path) {
            p.z = 1;
        }
        RequireSurface(Knife::Cut(mesh, path, options.closed_), "Free cut failed");
    } else if (eye) {
        RequireSurface(Knife::ProjectFrom(mesh, path, *eye, options), "Perspective cut failed");
    } else {
        RequireSurface(Knife::Project(mesh, path, kView, options), "Projected cut failed");
    }
    CheckTopology(mesh, 0, 2);
    RequireSurface(
        Doctor::Inspect(mesh).IsClean() && std::abs(Solids::Volume(mesh) - 8) < 1.e-5 &&
            std::abs(Area(mesh) - 24) < 1.e-5,
        "Changed original solid");
    uv      = mesh.GetHalfedgeProperty<glm::vec2>("h:topo:uv");
    faceTag = mesh.GetFaceProperty<int>("f:origin");
    for (auto face : mesh.Faces()) {
        RequireSurface(faceTag[face] >= 1 && faceTag[face] <= 6, "Lost original face");
        for (auto h : mesh.Halfedges(face)) {
            const auto expected = chart(ToGLM(mesh.ToVertexPosition(h)), faceTag[face]);
            RequireSurface(glm::distance(uv[h], expected) < 2.e-5, "UV chart discontinuity lost");
        }
    }
    texture = mesh.GetVertexProperty<glm::vec2>("v:topo:uv");
    color   = mesh.GetVertexProperty<glm::vec3>("v:topo:color");
    RequireSurface(texture && color, "Missing vertex layers after cut");
    for (auto v : mesh.Vertices()) {
        const auto p = ToGLM(mesh.GetPosition(v));
        RequireSurface(
            glm::distance(texture[v], chart(p, 0)) < 2.e-5 &&
                glm::distance(color[v], p * .25f + .5f) < 2.e-5,
            "Cut failed to interpolate continuous vertex attributes");
    }
    if (report) {
        std::printf(
            "%zu %zu %zu %.12g %.12g",
            mesh.VerticesCount(),
            mesh.EdgesCount(),
            mesh.FacesCount(),
            Solids::Volume(mesh),
            Area(mesh));
        for (auto v : mesh.Vertices()) {
            const auto p = mesh.GetPosition(v);
            std::printf(" %.9g %.9g %.9g", double(p[0]), double(p[1]), double(p[2]));
        }
        for (auto edge : mesh.Edges()) {
            const auto h = mesh.GetHalfedge(edge, 0);
            std::printf(
                " %zu %zu", size_t(mesh.FromVertex(h).Index()), size_t(mesh.ToVertex(h).Index()));
        }
        std::puts("");
    }
    const auto edited = mesh.MakeSnapshot();
    const auto after  = SurfaceState(mesh);
    RequireSurface(state != after && SurfaceState(*root) == state, "Cut leaked into root");
    mesh = *root;
    RequireSurface(SurfaceState(mesh) == state, "Failed to undo cut");
    mesh = *edited;
    RequireSurface(SurfaceState(mesh) == after, "Failed to redo cut");
}

/**
 * @brief Exercises multi-face cuts, isolated endpoints, projection misses and atomic rejection.
 */
void CheckEdges() {
    Mesh mesh;
    Solids::Box(mesh, {-1, -1, -1}, {1, 1, 1});
    const auto root = mesh.MakeSnapshot();
    const Path miss{
        {-2, 2, 1},
        { 2, 2, 1}
    };
    const Path line{
        {-2, 0, 1},
        { 2, 0, 1}
    };
    const glm::dvec3 eye(1, 0, 4);
    const Path       wire{
              {-2, .25f, 2},
              { 2, .25f, 2}
    };
    Compare(wire, {}, false, false, &eye);
    Compare(wire, {.through_ = true}, false, false, &eye);
    RequireSurface(
        !Knife::ProjectFrom(
            mesh,
            wire,
            {
                1, .25, 2
    }) &&
            !Knife::ProjectFrom(mesh, line, {NAN, 0, 4}) && !Knife::Project(mesh, miss, kView) &&
            !Knife::Project(mesh, line, {0, 0, 0}) &&
            !Knife::Cut(mesh, Path{{1, 1, 1}, {1, 1, 1}}) && mesh.SharesStateWith(*root),
        "Invalid cut committed");
    RequireSurface(
        Knife::Cut(
            mesh,
            Path{
                {-1, 0,  1},
                { 1, 0,  1},
                { 1, 0, -1}
    }),
        "Folded stroke failed");
    CheckTopology(mesh, 0, 2);
    RequireSurface(
        mesh.FacesCount() == 8 && mesh.VerticesCount() == 11 && Doctor::Inspect(mesh).IsClean(),
        "Folded stroke split a shared edge twice");
    mesh = *root;
    RequireSurface(
        Knife::Cut(
            mesh,
            Path{
                {-.4f, 0, 1},
                { .4f, 0, 1}
    }),
        "Interior cut failed");
    CheckTopology(mesh, 0, 2);
    mesh = *root;
    RequireSurface(Knife::Project(mesh, line, {0, 0, 1}), "Reverse view failed");
    for (auto v : mesh.Vertices()) {
        if (v.Index() >= 8) {
            RequireSurface(mesh.GetPosition(v)[2] == -1, "Back layer selected");
        }
    }

    mesh = *root;
    const Path cross{
        { -2, -.5, 2},
        { .7,  .5, 2},
        {-.7,  .5, 2},
        {  2, -.5, 2}
    };
    RequireSurface(
        Knife::Project(mesh, cross, kView) && Doctor::Inspect(mesh).IsClean(),
        "Self-crossing wire did not share one vertex");
    CheckTopology(mesh, 0, 2);
    mesh = *root;
    RequireSurface(
        Knife::Project(mesh, line, {.2, .1, -1}, {.through_ = true}) &&
            Doctor::Inspect(mesh).IsClean() && std::abs(Solids::Volume(mesh) - 8) < 1.e-5,
        "Oblique cut failed");
    CheckTopology(mesh, 0, 2);
    mesh = *root;
    RequireSurface(
        !Knife::Project(
            mesh,
            Path{
                {0, 0, 0},
                {0, 0, 1}
    },
            kView) &&
            !Knife::Cut(mesh, Path{{-1, 0, 1}, {1, 0, -1}}) &&
            !Knife::Project(mesh, Path{{0, 0, 0}, {NAN, 1, 1}}, kView) &&
            mesh.SharesStateWith(*root),
        "Invalid stroke changed a mesh");

    Mesh       sheet;
    const auto a = sheet.AddVertex(-1, -1, 0), b = sheet.AddVertex(0, -1, 0),
               c = sheet.AddVertex(1, -1, 0);
    const auto d = sheet.AddVertex(-1, 1, 0), e = sheet.AddVertex(0, 1, 0),
               f = sheet.AddVertex(1, 1, 0);
    sheet.AddQuad(a, b, e, d);
    sheet.AddQuad(b, c, f, e);
    RequireSurface(Knife::Project(sheet, line, kView), "Two-face sheet cut failed");
    CheckTopology(sheet, 1, 1);
    RequireSurface(sheet.FacesCount() == 4 && sheet.VerticesCount() == 9, "Sheet has a T junction");
}

/**
 * @brief Reads independently generated Blender stroke inputs from standard input.
 */
void Reference() {
    size_t   count;
    bool     closed, through;
    unsigned kind;
    while (std::cin >> closed >> through >> kind >> count) {
        glm::dvec3 eye;
        if (kind == 2) {
            std::cin >> eye.x >> eye.y >> eye.z;
        }
        Path path(count);
        for (auto& p : path) {
            std::cin >> p.x >> p.y;
            p.z = 2;
        }
        Compare(path, {closed, through}, kind == 1, true, kind == 2 ? &eye : nullptr);
    }
}

}

/**
 * @brief Runs the built-in regression cases or a streamed Knife Project comparison.
 * @param argc Number of arguments.
 * @param argv Optional reference mode.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "reference") {
            Reference();
            return 0;
        }
        CheckEdges();
        for (int i = 0; i < 16; ++i) {
            const float y = (i - 7.5f) * .06f;
            Path        loop;
            for (int j = 0; j < 3 + i % 7; ++j) {
                const double angle = 2 * std::numbers::pi * j / (3 + i % 7);
                loop.emplace_back(.43 * std::cos(angle), .32 * std::sin(angle) + y, 2);
            }
            for (int mode = 0; mode < 3; ++mode) {
                Compare(
                    {
                        {-1.5f,        y, 2},
                        { 1.5f, y + .12f, 2}
                },
                    {false, mode == 1},
                    mode == 2,
                    false);
                Compare(
                    {
                        {-1.25f,        y, 2},
                        { -.34f, y + .24f, 2},
                        {  .35f,  y - .1f, 2},
                        { 1.25f,        y, 2}
                },
                    {false, mode == 1},
                    mode == 2,
                    false);
                Compare(loop, {true, mode == 1}, mode == 2, false);
            }
        }
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Knife failure: %s\n", error.what());
        return 1;
    }
}
