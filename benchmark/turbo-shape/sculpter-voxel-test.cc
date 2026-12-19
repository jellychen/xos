/**
 * @file sculpter-voxel-test.cc
 * @brief Verifies closed voxel reconstruction, channel transfer and sculpt history.
 */

#include "doctor-fixtures.h"
#include "surface-state.h"
#include "surface-topology.h"

#include <sculpter/sculpter.h>
#include <surface/doctor/doctor.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <limits>

namespace {

using namespace XOS::TS;
using namespace XOS::TS::Surface;
using namespace XOS::TS::Sculpter;
using namespace XOS::TS::Test;

/**
 * @brief Validates a colored cube, its sculpt baseline and both branches of history.
 * @param spacing Voxel spacing in model units.
 */
void CheckRebuild(float spacing) {
    auto mesh = std::make_shared<Mesh>();
    Solids::Box(*mesh, {-1, -1, -1}, {1, 1, 1});
    LabelSurface(*mesh, 19);
    auto color = mesh->AddVertexProperty<glm::vec3>("v:topo:color");
    auto mask  = mesh->AddVertexProperty<float>("v:sculpt:mask", .2f);
    auto group = mesh->AddFaceProperty<int>("f:sculpt:set", 7);
    for (auto v : mesh->Vertices()) {
        color.Set(v, .5f * (ToGLM(mesh->GetPosition(v)) + 1.f));
    }
    Session     session(mesh);
    const auto  start    = session.TakeSnapshot();
    const auto  original = mesh->MakeSnapshot();
    const auto  words    = SurfaceState(*mesh);
    const Brush draw(Tool::DRAW, .7);
    RequireSurface(
        session.BeginStroke(draw) && !session.VoxelRemesh(spacing), "Rebuilt during a stroke");
    session.CancelStroke();
    RequireSurface(session.VoxelRemesh(spacing), "Failed to remesh a closed solid");
    RequireSurface(Doctor::Inspect(*mesh).IsClean() && mesh->FacesCount() > 6, "Bad rebuilt solid");
    CheckTopology(*mesh, 0, 2);
    const double volume = Solids::Volume(*mesh);
    RequireSurface(std::abs(volume - 8) < .6, "Wrong voxel volume");
    const auto base = mesh->GetVertexProperty<Point>("v:sculpt:base");
    color           = mesh->GetVertexProperty<glm::vec3>("v:topo:color");
    mask            = mesh->GetVertexProperty<float>("v:sculpt:mask");
    group           = mesh->GetFaceProperty<int>("f:sculpt:set");
    RequireSurface(base && color && mask && group, "Missing sculpt channels");
    for (auto v : mesh->Vertices()) {
        const auto position = ToGLM(mesh->GetPosition(v));
        RequireSurface(
            ToGLM(base[v]) == position && std::abs(mask[v] - .2f) < 1.e-5f &&
                glm::distance(color[v], .5f * (position + 1.f)) < spacing,
            "Bad reprojection");
    }
    for (auto f : mesh->Faces()) {
        RequireSurface(group[f] == 7, "Lost face set");
    }
    const auto rebuilt = mesh->MakeSnapshot();
    RequireSurface(
        session.Undo() && mesh->SharesStateWith(*original) && SurfaceState(*mesh) == words &&
            session.Redo() && mesh->SharesStateWith(*rebuilt),
        "Incorrect history");
    RequireSurface(
        session.Apply(
            draw,
            Sample{
                {0, 0, 1},
                {0, 0, 1}
    }) &&
            session.Undo(),
        "Cannot sculpt rebuilt geometry");
    RequireSurface(
        session.Rollback(start) && mesh->SharesStateWith(*original), "Rollback lost input");
    for (auto value : {0.f, -1.f, 1.e-10f, std::numeric_limits<float>::infinity()}) {
        RequireSurface(
            !session.VoxelRemesh(value) && mesh->SharesStateWith(*original),
            "Bad spacing committed");
    }
    mesh->SetPosition(Vertex(0), Point(0, 0, 0));
    RequireSurface(!session.VoxelRemesh(spacing), "Stale version accepted");
    std::printf(
        "spacing %.4g, faces %zu, signed volume %.8g\n", spacing, rebuilt->FacesCount(), volume);
}

/**
 * @brief Stresses grid-aligned and oblique solid edges at one hundred distinct poses.
 */
void CheckObliqueSolids() {
    double peak = 0;
    for (unsigned i = 0; i < 100; ++i) {
        auto mesh = std::make_shared<Mesh>();
        Solids::Box(*mesh, {-1, -1, -1}, {1, 1, 1});
        const double a = .31 * i, b = .09 * i;
        for (auto v : mesh->Vertices()) {
            const auto   p = mesh->GetPosition(v);
            const double x = p[0] * std::cos(a) - p[1] * std::sin(a);
            const double y = p[0] * std::sin(a) + p[1] * std::cos(a);
            mesh->SetPosition(
                v,
                Point(
                    x + .005 * i,
                    y * std::cos(b) - p[2] * std::sin(b),
                    y * std::sin(b) + p[2] * std::cos(b)));
        }
        const auto original = mesh->MakeSnapshot();
        Session    session(mesh);
        RequireSurface(session.VoxelRemesh(.09f + .001f * (i % 25)), "Oblique cube rejected");
        CheckTopology(*mesh, 0, 2);
        RequireSurface(Doctor::Inspect(*mesh).IsClean(), "Ambiguous voxel crossing survived");
        peak = std::max(peak, std::abs(Solids::Volume(*mesh) / 8 - 1));
        RequireSurface(
            session.Undo() && mesh->SharesStateWith(*original), "Changed oblique source");
    }
    RequireSurface(peak < .015, "Excessive volume loss on rotated cubes");
    std::printf("100 oblique cubes, maximum relative volume error %.9g\n", peak);
}

}

/**
 * @brief Runs several grid alignments and verifies rejection of a sheet.
 * @return Zero after every commit and rejection check succeeds.
 */
int main() {
    try {
        for (auto spacing : {.16f, .125f, .093f, .06f}) {
            CheckRebuild(spacing);
        }
        CheckObliqueSolids();
        auto mesh = std::make_shared<Mesh>();
        Solids::Box(*mesh, {-1, -1, -1}, {1, 1, 1}, false);
        Session session(mesh);
        RequireSurface(!session.VoxelRemesh(.1f) && !session.Undo(), "Open shell consumed undo");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Voxel sculpt failure: %s\n", error.what());
        return 1;
    }
}
