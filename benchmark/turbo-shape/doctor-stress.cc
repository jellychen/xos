/**
 * @file doctor-stress.cc
 * @brief Stresses reconstruction with independent planar intersection volumes and exact rollback.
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
 * @brief Computes projected area from the closed 2D boundary.
 * @param ring Counterclockwise footprint.
 * @return Signed area.
 */
double Area(const std::vector<glm::dvec2>& ring) {
    double sum = 0;
    for (size_t i = 0; i < ring.size(); ++i) {
        const auto a = ring[i], b = ring[(i + 1) % ring.size()];
        sum += a.x * b.y - b.x * a.y;
    }
    return sum / 2;
}

/**
 * @brief Clips a rotated rectangle to the unit square in the independent reference plane.
 * @param input Source footprint.
 * @return Exact analytic intersection area up to double arithmetic.
 */
double Common(const std::vector<glm::dvec2>& input) {
    auto ring = input;
    for (int axis : {0, 1}) {
        for (double side : {0., 1.}) {
            std::vector<glm::dvec2> next;
            for (size_t i = 0; i < ring.size(); ++i) {
                const auto a = ring[i], b = ring[(i + 1) % ring.size()];
                const auto inside = [&](const auto& v) {
                    return side == 0 ? v[axis] >= 0 : v[axis] <= 1;
                };
                if (inside(a)) {
                    next.push_back(a);
                }
                if (inside(a) != inside(b)) {
                    next.push_back(a + (b - a) * ((side - a[axis]) / (b[axis] - a[axis])));
                }
            }
            ring.swap(next);
        }
    }
    return Area(ring);
}

/**
 * @brief Generates translated, rotated, coplanar and tangent configurations.
 * @param mesh Initially empty version.
 * @param seed Deterministic case identifier.
 * @return Volume of the exact union of the float-valued inputs.
 */
double Build(Mesh& mesh, unsigned seed) {
    std::minstd_rand random(seed + 7);
    const auto       fraction = [&] { return (1 + random() % 1023) / 1024.; };
    const double     angle    = seed % 2 ? fraction() * 1.57 : 0;
    const double     x = fraction() * .75, y = fraction() * .75;
    const float      z = seed % 7 == 0 ? 0 : float(fraction() * .75);
    Solids::Box(mesh);
    Solids::Box(mesh, {0, 0, z}, {1, 1, z + 1}, true, true, seed % 13 == 0);
    std::vector<glm::dvec2> footprint;
    for (unsigned i = 8; i < 16; ++i) {
        const auto   point = mesh.GetPosition(Vertex(i));
        const double a = point[0] - .5, b = point[1] - .5;
        const float  u = .5 + x + a * std::cos(angle) - b * std::sin(angle);
        const float  v = .5 + y + a * std::sin(angle) + b * std::cos(angle);
        mesh.SetPosition(Vertex(i), Point(u, v, point[2]));
        if (i < 12) {
            footprint.emplace_back(u, v);
        }
    }
    return 1 + Area(footprint) - (1. - z) * Common(footprint);
}

}

/**
 * @brief Verifies all successful edits and every refused input in release builds.
 * @param argc Argument count.
 * @param argv Optional number of trials and initial seed.
 * @return Nonzero on an erroneous result or a run accepting no cases.
 */
int main(int argc, char** argv) {
    using Clock                    = std::chrono::steady_clock;
    const unsigned        count    = argc > 1 ? std::strtoul(argv[1], nullptr, 10) : 100000;
    const unsigned        start    = argc > 2 ? std::strtoul(argv[2], nullptr, 10) : 0;
    size_t                accepted = 0;
    std::array<size_t, 8> failures{};
    double                maximum = 0;
    std::vector<double>   times;
    for (unsigned i = 0; i < count; ++i) {
        Mesh       mesh;
        const auto expected = Build(mesh, start + i);
        LabelSurface(mesh, i);
        const auto saved = mesh.MakeSnapshot();
        const auto state = SurfaceState(mesh);
        Report     report;
        const auto begin = Clock::now();
        const bool ok    = Repair(mesh, {}, &report);
        times.push_back(std::chrono::duration<double, std::micro>(Clock::now() - begin).count());
        RequireSurface(SurfaceState(*saved) == state, "Stress input snapshot changed");
        if (!ok) {
            RequireSurface(
                !report.IsClean() && report.repair_error_ != RepairError::NONE &&
                    mesh.SharesStateWith(*saved) && SurfaceState(mesh) == state,
                "Failed repair changed caller state");
            ++failures.at(size_t(report.repair_error_));
            continue;
        }
        ++accepted;
        const auto error = std::abs(Solids::Volume(mesh) - expected);
        maximum          = std::max(maximum, error);
        if (error > 2e-6 || !report.IsClean() || !Inspect(mesh).IsClean()) {
            std::fprintf(
                stderr, "bad seed=%u expected=%.12g error=%.12g\n", i + start, expected, error);
            return 1;
        }
        CheckTopology(mesh, 0);
        if (i % 100 == 0) {
            RequireSurface(Repair(mesh) && Inspect(mesh).IsClean(), "Repeat repair failed");
        }
    }
    if (!accepted) {
        return 1;
    }
    std::sort(times.begin(), times.end());
    std::printf(
        "start=%u cases=%u accepted=%zu refused=%zu max_abs_error=%.9g p50_us=%.3f p95_us=%.3f "
        "p99_us=%.3f\n",
        start,
        count,
        accepted,
        count - accepted,
        maximum,
        times[count / 2],
        times[count * 95ull / 100],
        times[count * 99ull / 100]);
    for (size_t i = 0; i < failures.size(); ++i) {
        if (failures[i]) {
            std::printf("failure_stage=%zu count=%zu\n", i, failures[i]);
        }
    }
    return 0;
}
