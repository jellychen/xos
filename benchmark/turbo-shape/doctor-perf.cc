/**
 * @file doctor-perf.cc
 * @brief Times verified first-hit, grouped contact, full audit and hole-repair workflows.
 */

#include "surface-sample.h"

#include <surface/doctor/doctor.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Surface::Doctor;
using namespace XOS::TS::Test;

/**
 * @brief Warms up the worker pool and times five independently verified calls.
 * @param run Operation including its output checks.
 * @return Median wall time in milliseconds.
 */
double Median(const auto& run) {
    using Clock = std::chrono::steady_clock;
    std::array<double, 5> samples;
    run();
    for (auto& value : samples) {
        const auto start = Clock::now();
        run();
        value = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    }
    std::sort(samples.begin(), samples.end());
    return samples[2];
}

/**
 * @brief Adds disconnected cutting triangles at separated azimuths of a torus.
 * @param mesh Unscaled periodic torus with outer radius four.
 * @param count Number of independent contacts.
 */
void Pierce(Mesh& mesh, unsigned count) {
    for (unsigned i = 0; i < count; ++i) {
        const auto angle = i * 2 * std::numbers::pi / count;
        const auto point = [&](double radius, double z) {
            return mesh.AddVertex(radius * std::cos(angle), radius * std::sin(angle), z);
        };
        mesh.AddTriangle(point(3.8, .013), point(4.2, .024), point(4.1, .082));
    }
}

/**
 * @brief Tests a clean surface, one puncture and sixteen separated punctures.
 * @param columns Periodic grid width.
 * @param rows Periodic grid height.
 */
void Run(unsigned columns, unsigned rows) {
    auto clean = MakeSample(SampleKind::TORUS, columns, rows, true, 0);
    auto hole  = clean->MakeSnapshot();
    hole->DeleteFace(Face(0));
    const auto repair = Median([&] {
        auto   trial = hole->MakeSnapshot();
        Report report;
        RequireSurface(
            Repair(*trial, {}, &report) && report.IsClean() &&
                trial->FacesCount() == clean->FacesCount(),
            "Hole repair failed");
    });
    for (unsigned count : {0u, 1u, 16u}) {
        auto mesh = clean->MakeSnapshot();
        Pierce(*mesh, count);
        const auto   status = count ? IntersectionStatus::INTERSECTING : IntersectionStatus::CLEAR;
        const double first  = Median([&] {
            RequireSurface(CheckSelfIntersections(*mesh) == status, "Unexpected contact status");
        });
        const double all    = Median([&] {
            std::vector<IntersectionGroup> groups;
            RequireSurface(
                FindSelfIntersections(*mesh, groups) == status && groups.size() == count,
                "Lost contact region");
        });
        const double full   = Median([&] {
            const auto report = Inspect(*mesh);
            RequireSurface(
                report.complete_ && report.IsClean() == !count &&
                    report.intersections_.size() == count,
                "Unexpected full diagnosis");
        });
        std::printf(
            "%zu,%u,%.6f,%.6f,%.6f,%.6f\n",
            size_t(mesh->FacesCount()),
            count,
            first,
            all,
            full,
            repair);
        std::fflush(stdout);
    }
}

}

/**
 * @brief Measures two mesh sizes using the same generator and query conditions.
 * @return Zero after every timed operation met its correctness criteria.
 */
int main() {
    std::puts("faces,regions,first_ms,groups_ms,inspect_ms,base_one_hole_repair_ms");
    Run(256, 208);
    Run(768, 672);
    return 0;
}
