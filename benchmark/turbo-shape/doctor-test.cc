/**
 * @file doctor-test.cc
 * @brief Checks repair against known solids, independently audited topology and exact COW history.
 */

#include "doctor-fixtures.h"
#include "surface-state.h"
#include "surface-topology.h"

#include <surface/doctor/doctor.h>

#include <cstdio>
#include <limits>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Surface::Doctor;
using namespace XOS::TS::Test;
using XOS::TS::Test::Solids::Box;
using XOS::TS::Test::Solids::Volume;

/**
 * @brief Compares snapshots including all four independently labeled property domains.
 * @param mesh Input model and repaired result.
 * @param expected Positive reference volume or zero to require a transactional refusal.
 * @param euler Expected Euler characteristic.
 * @param options Limits for this case.
 * @throws std::runtime_error On a false acceptance, false rejection or history change.
 */
void Verify(Mesh& mesh, double expected, int euler = 2, const Options& options = {}) {
    LabelSurface(mesh, 42);
    const auto parent   = mesh.MakeSnapshot();
    const auto original = SurfaceState(mesh);
    Report     report;
    const bool success = Repair(mesh, options, &report);
    RequireSurface(SurfaceState(*parent) == original, "Snapshot changed");
    if (success != (expected > 0)) {
        std::fprintf(
            stderr,
            "volume=%g clean=%d open=%zu short=%zu flat=%zu groups=%zu unresolved=%zu faces=%zu\n",
            expected,
            success,
            report.open_halfedges_.size(),
            report.degenerate_edges_.size(),
            report.degenerate_faces_.size(),
            report.intersections_.size(),
            report.unresolved_faces_.size(),
            size_t(mesh.FacesCount()));
        throw std::runtime_error("Unexpected repair decision");
    }
    if (!success) {
        RequireSurface(report.repair_error_ != RepairError::NONE, "Missing error stage");
        RequireSurface(
            !report.IsClean() && mesh.SharesStateWith(*parent) && SurfaceState(mesh) == original,
            "Rejected repair leaked changes");
        return;
    }
    RequireSurface(
        report.IsClean() && Inspect(mesh, options).IsClean() && IsWatertight(mesh), "Dirty result");
    CheckTopology(mesh, 0, euler);
    RequireSurface(std::abs(Volume(mesh) - expected) <= 1e-6 * expected, "Wrong solid volume");
    const auto saved    = mesh.MakeSnapshot();
    const auto repaired = SurfaceState(mesh);
    RequireSurface(
        Repair(mesh, options) && mesh.SharesStateWith(*saved),
        "Second repair modified a clean model");
    mesh = *parent;
    RequireSurface(SurfaceState(mesh) == original, "Undo lost properties");
    mesh = *saved;
    RequireSurface(SurfaceState(mesh) == repaired, "Redo changed geometry");
}

/**
 * @brief Exercises disjoint holes, cap limits and matching sides across an actual crack.
 */
void Openings() {
    Mesh hole;
    Box(hole, {0, 0, 0}, {1, 1, 1}, false, false);
    std::vector<Halfedge> open;
    RequireSurface(
        !IsWatertight(hole, &open) && open.size() == 8 && Inspect(hole).open_halfedges_ == open,
        "Incomplete open rim list");
    for (auto h : open) {
        RequireSurface(
            hole.IsBoundary(h) && !hole.IsBoundary(hole.OppositeHalfedge(h)),
            "Wrong boundary side");
    }
    auto limited = hole.MakeSnapshot();
    Verify(*limited, 0, 2, {.max_hole_edges_ = 3});
    Verify(hole, 1);
    for (int split = 0; split <= 1; ++split) {
        Mesh seam;
        Box(seam, {0, 0, 0}, {1, 1, 1}, true, false);
        if (split) {
            seam.InsertVertex(seam.FindHalfedge(Vertex(4), Vertex(5)), Point(.5, 0, 1));
        }
        Box(seam, {0, 0, 1.0000008f}, {1, 1, 2}, false, true);
        Verify(seam, 2, 2, {.max_hole_edges_ = 3});
        RequireSurface(
            seam.VerticesCount() == 12 + split && seam.FacesCount() == 10,
            "Seam was capped or lost a corner");
    }
    Mesh thin;
    Box(thin, {0, 0, 0}, {1, 1, 1});
    Box(thin, {0, 0, 1.0000005f}, {1, 1, 2});
    Verify(thin, 2, 4);
    Mesh tiny;
    Box(tiny);
    Box(tiny, {-1e-8f, -1e-8f, -1e-8f}, {-0.5e-8f, -0.5e-8f, -0.5e-8f});
    Verify(tiny, 0);
}

/**
 * @brief Tests actual short edges, flat fan triangles, malformed rings and a folded patch.
 */
void Defects() {
    for (double offset : {0., 1e-9}) {
        Mesh small;
        Box(small);
        small.InsertVertex(small.FindHalfedge(Vertex(0), Vertex(1)), Point(offset, 0, 0));
        RequireSurface(Inspect(small).degenerate_edges_.size() == 1, "Missed a short edge");
        Verify(small, 1);
    }
    Mesh isolated;
    Box(isolated);
    isolated.AddVertex(0, 0, 0);
    RequireSurface(Inspect(isolated).isolated_vertices_.size() == 1, "Missing isolated vertex");
    Verify(isolated, 1);
    Mesh broken;
    Box(broken);
    const auto first = broken.GetHalfedge(Face(5));
    broken.SetNextHalfedge(broken.NextHalfedge(first), first);
    const auto report = Inspect(broken);
    RequireSurface(
        report.degenerate_faces_ == std::vector<Face>{Face(5)} && !report.complete_,
        "Two-sided face missed");
    Verify(broken, 1);

    for (float z : {1.f, -1.f}) {
        Mesh fan;
        Box(fan, {0, 0, 0}, {1, 1, 1}, true, false);
        const auto center = fan.AddVertex(.5, z > 0 ? 1e-9f : .5f, z);
        for (unsigned i = 0; i < 4; ++i) {
            fan.AddTriangle(Vertex(i + 4), Vertex((i + 1) % 4 + 4), center);
        }
        const auto diagnosis = Inspect(fan);
        RequireSurface(
            z > 0 ? diagnosis.degenerate_faces_.size() == 1 && diagnosis.degenerate_edges_.empty()
                  : !diagnosis.intersections_.empty(),
            "Missing flat or inverted region");
        Verify(fan, 1);
    }
    Mesh invalid;
    Box(invalid);
    invalid.GetVertexProperty<Point>("v:point").Set(
        Vertex(0), Point(0, 0, std::numeric_limits<Scalar>::quiet_NaN()));
    Verify(invalid, 0);
}

/**
 * @brief Distinguishes local face contact sets even when one large source face occurs twice.
 */
void Groups() {
    Mesh mesh;
    mesh.AddQuad(
        mesh.AddVertex(-5, -5, 0),
        mesh.AddVertex(5, -5, 0),
        mesh.AddVertex(5, 5, 0),
        mesh.AddVertex(-5, 5, 0));
    for (float x : {-2.f, 2.f}) {
        mesh.AddTriangle(
            mesh.AddVertex(x, 0, -1), mesh.AddVertex(x, 0, 1), mesh.AddVertex(x, 1, 1));
    }
    std::vector<IntersectionGroup> groups;
    RequireSurface(
        FindSelfIntersections(mesh, groups) == IntersectionStatus::INTERSECTING &&
            groups.size() == 2,
        "Merged disconnected contact regions");
    for (unsigned i = 0; i < 2; ++i) {
        RequireSurface(
            groups[i].faces_ == std::vector<Face>{Face(0), Face(i + 1)} &&
                groups[i].pairs_.size() == 1,
            "Incorrect source faces");
    }
    Verify(mesh, 0);
    Mesh crossed;
    crossed.AddQuad(
        crossed.AddVertex(0, 0, 0),
        crossed.AddVertex(1, 1, 0),
        crossed.AddVertex(0, 1, 0),
        crossed.AddVertex(1, 0, 0));
    const auto report = Inspect(crossed);
    RequireSurface(
        report.intersections_.size() == 1 && report.intersections_[0].faces_.size() == 1,
        "Missed a self-crossed polygon");
    Verify(crossed, 0);
}

/**
 * @brief Checks orientation parity, independent overlapping solids and known analytic volume.
 */
void ShellTests() {
    Mesh reversed;
    Box(reversed, {0, 0, 0}, {1, 1, 1}, true, true, true);
    RequireSurface(Inspect(reversed).reversed_faces_.size() == 6, "Inside-out shell missed");
    Verify(reversed, 1);
    Mesh hollow;
    Box(hollow, {-2, -2, -2}, {2, 2, 2});
    Box(hollow, {-1, -1, -1}, {1, 1, 1});
    Box(hollow, {-.5, -.5, -.5}, {.5, .5, .5});
    RequireSurface(Inspect(hollow).reversed_faces_.size() == 6, "Wrong cavity depth");
    Verify(hollow, 57, 6);
    Mesh pairs;
    for (float x : {0.f, 4.f}) {
        Box(pairs, {x, 0, 0}, {x + 1, 1, 1});
        Box(pairs, {x + .5f, .5, .5}, {x + 1.5f, 1.5, 1.5});
    }
    RequireSurface(
        Inspect(pairs).intersections_.size() == 2, "Incorrect number of shell crossings");
    Verify(pairs, 3.75, 4);
    for (unsigned i = 0; i < 256; ++i) {
        const float a = (1 + (i * 17) % 31) / 32.f, b = (1 + (i * 7) % 29) / 32.f,
                    c = (1 + (i * 3) % 23) / 32.f;
        Mesh overlap;
        Box(overlap);
        Box(overlap, {a, b, c}, {a + 1, b + 1, c + 1});
        Verify(overlap, 2. - (1. - a) * (1. - b) * (1. - c));
    }
}

}

/**
 * @brief Runs the print-solid fixtures in both parallel and serial builds.
 * @return Zero after all independent checks pass.
 */
int main() {
    Openings();
    Defects();
    Groups();
    ShellTests();
    return 0;
}
