/**
 * @file doctor-combined.cc
 * @brief Repairs simultaneous defects with known component counts and independent volumes.
 */

#include "doctor-fixtures.h"
#include "surface-state.h"
#include "surface-topology.h"

#include <surface/doctor/doctor.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>

namespace {

using namespace XOS::TS::Test;
using namespace XOS::TS::Surface;
using namespace XOS::TS::Surface::Doctor;

/**
 * @brief Combines curved patches, multiple overlapping solids, a fold, cavities and a slit.
 * @param mesh Damaged periodic surface extended in place.
 * @param seed Encodes distinct intersection offsets and controls independent defect choices.
 * @param expected Accumulated reference material volume.
 * @return Expected Euler characteristic after reconstruction.
 */
int Damage(Mesh& mesh, unsigned seed, double& expected) {
    std::minstd_rand random(seed + 1);
    const bool       torus = seed % 2 == 0;
    int              euler = torus ? 0 : 2;
    const auto       first = Face(random() % (mesh.FacesCount() - 2));
    mesh.DeleteFace(first);
    mesh.AddVertex(0, 0, 0);

    /*
     * The first pair uniquely encodes the sample index with dyadic coordinates.
     * Each other pair is independent, including inward and coplanar configurations.
     */
    const unsigned pairs = 1 + seed % 3;
    for (unsigned i = 0; i < pairs; ++i) {
        const float x = 7 + 3 * i;
        const float a = (1 + (i ? random() : seed) % 503) / 1024.f;
        const float b = (1 + (i ? random() : seed / 503) % 503) / 1024.f;
        const float c = seed % 7 == 0 ? 0 : (1 + random() % 63) / 128.f;
        Solids::Box(mesh, {x, 0, 0}, {x + 1, 1, 1});
        Solids::Box(mesh, {x + a, b, c}, {x + a + 1, b + 1, c + 1}, true, true, seed % 5 == 0);
        expected += 2 - (1. - a) * (1. - b) * (1. - c);
        euler += 2;
    }

    /*
     * A folded fan crosses its own bottom wall, independently of the other
     * intersections. Include a signed-volume cancellation every fifth case.
     */
    const auto start = mesh.VerticesSize();
    Solids::Box(mesh, {-9, 0, 0}, {-8, 1, 1}, true, false);
    auto v = mesh.AddVertex(-8.5, .5, -1. - seed % 5);
    for (size_t i = 0; i < 4; ++i) {
        mesh.AddTriangle(Vertex(start + 4 + i), Vertex(start + 4 + (i + 1) % 4), v);
    }
    expected += 1;
    euler += 2;

    /*
     * Two open rims have unequal sampling. Introduce an actual collapsed
     * edge away from the seam so both repair mechanisms run on one version.
     */
    const auto bottom = mesh.VerticesSize();
    Solids::Box(mesh, {-13, 0, 0}, {-12, 1, 1}, true, false);
    const auto side = mesh.FindHalfedge(Vertex(bottom), Vertex(bottom + 1));
    mesh.InsertVertex(side, Point(-13, 0, 0));
    if (seed % 2) {
        mesh.InsertVertex(
            mesh.FindHalfedge(Vertex(bottom + 4), Vertex(bottom + 5)), Point(-12.5, 0, 1));
    }
    Solids::Box(mesh, {-13, 0, 1.0000005f}, {-12, 1, 2}, false, true);
    expected += 2;
    euler += 2;

    if (seed % 3 != 1) {
        Solids::Box(mesh, {0, -10, 0}, {2, -8, 2});
        Solids::Box(mesh, {.5, -9.5, .5}, {1.5, -8.5, 1.5});
        expected += 7;
        euler += 4;
    }
    if (seed % 4 == 0) {
        Solids::Box(mesh, {0, 8, 0}, {1, 9, 1});
        const auto face = Face(mesh.FacesSize() - 1);
        const auto h    = mesh.GetHalfedge(face);
        mesh.SetNextHalfedge(mesh.NextHalfedge(h), h);
        expected += 1;
        euler += 2;
    }

    /*
     * Two to seven nested boundaries alternate material and void. The
     * deepest island itself consists of crossing, independently wound solids.
     */
    const unsigned layers = 2 + seed % 6;
    for (unsigned i = 0; i < layers; ++i) {
        const float r = 3.f - .25f * i;
        Solids::Box(mesh, {-r, 15 - r, -r}, {r, 15 + r, r}, true, true, random() % 2);
        expected += (i % 2 ? -8. : 8.) * r * r * r;
        euler += 2;
    }
    const float shift = (1 + random() % 63) / 128.f;
    Solids::Box(mesh, {-.5f, 14.5f, -.5f}, {.5f, 15.5f, .5f});
    Solids::Box(mesh, {shift - .5f, 14.75f, -.25f}, {shift + .5f, 15.75f, .75f});
    expected += (layers % 2 ? -1. : 1.) * (2. - (1. - shift) * .75 * .75);
    euler += 2;
    if (torus) {
        /*
         * An independent solid in the tunnel is inside the torus box but
         * outside its material. Bounding-box containment alone fails here.
         */
        Solids::Box(mesh, {-.25f, -.25f, -.25f}, {.25f, .25f, .25f}, true, true, true);
        expected += .125;
        euler += 2;
    }
    return euler;
}

}

/**
 * @brief Tests adaptation across independent defect families in each generated model.
 * @param argc Argument count.
 * @param argv Optional case count and first case identifier.
 * @return Nonzero on a failed repair or any incorrect accepted model.
 */
int main(int argc, char** argv) {
    const unsigned count = argc > 1 ? std::strtoul(argv[1], nullptr, 10) : 100000;
    const unsigned start = argc > 2 ? std::strtoul(argv[2], nullptr, 10) : 0;
    using Clock          = std::chrono::steady_clock;
    std::vector<double> times;
    size_t              rejected = 0, total = 0;
    double              maximum = 0;
    for (unsigned i = 0; i < count; ++i) {
        const unsigned seed = start + i;
        auto           mesh = MakeSample(
            seed % 2 ? SampleKind::PRISM : SampleKind::TORUS,
            6 + seed % 9,
            5 + (seed / 9) % 8,
            true,
            seed);
        const auto protectedCount = mesh->VerticesSize();
        double     expected       = Solids::Volume(*mesh);
        const auto euler          = Damage(*mesh, seed, expected);
        total += mesh->FacesCount();
        LabelSurface(*mesh, seed % 60000);
        auto       saved = mesh->MakeSnapshot();
        const auto state = SurfaceState(*mesh);
        Report     report;
        const auto begin = Clock::now();
        const bool ok    = Repair(*mesh, {}, &report);
        times.push_back(std::chrono::duration<double, std::micro>(Clock::now() - begin).count());
        RequireSurface(SurfaceState(*saved) == state, "Snapshot changed during combined repair");
        if (!ok) {
            if (++rejected <= 10) {
                std::fprintf(
                    stderr,
                    "rejected seed=%u stage=%d groups=%zu\n",
                    seed,
                    int(report.repair_error_),
                    report.intersections_.size());
            }
            RequireSurface(
                SurfaceState(*mesh) == state && mesh->SharesStateWith(*saved),
                "Failed repair changed source");
            continue;
        }
        CheckTopology(*mesh, 0, euler);
        const auto        labels = mesh->GetVertexProperty<uint32_t>("v:sample");
        std::vector<bool> found(protectedCount);
        for (auto v : mesh->Vertices()) {
            const uint32_t id = labels[v] - (seed % 60000 + 1) * 65537u;
            if (id < protectedCount && labels[v] != 0) {
                const auto& p = mesh->GetPosition(v);
                const auto& q = saved->GetPosition(Vertex(id));
                for (int axis = 0; axis < 3; ++axis) {
                    RequireSurface(p[axis] == q[axis], "Unrelated geometry moved");
                }
                found[id] = true;
            }
        }
        RequireSurface(
            std::find(found.begin(), found.end(), false) == found.end(),
            "Original curved region lost a vertex");
        const double error = std::abs(Solids::Volume(*mesh) - expected);
        maximum            = std::max(maximum, error);
        if (error > expected * 1e-6 || !report.IsClean() || !Inspect(*mesh).IsClean()) {
            std::fprintf(
                stderr, "wrong seed=%u expected=%.12g error=%.12g\n", seed, expected, error);
            return 1;
        }
        if (i % 250 == 0) {
            const auto result = mesh->MakeSnapshot();
            RequireSurface(
                Repair(*mesh) && mesh->SharesStateWith(*result), "Repaired model changed");
            *mesh = *saved;
            RequireSurface(SurfaceState(*mesh) == state, "Combined undo changed");
            *mesh = *result;
        }
    }
    if (times.empty()) {
        return 1;
    }
    std::sort(times.begin(), times.end());
    std::printf(
        "combined=%u rejected=%zu faces=%zu max_volume_error=%.12g p50_us=%.3f p95_us=%.3f "
        "p99_us=%.3f\n",
        count,
        rejected,
        total,
        maximum,
        times[count / 2],
        times[count * 95ull / 100],
        times[count * 99ull / 100]);
    return rejected ? 1 : 0;
}
