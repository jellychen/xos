/**
 * @file boolean-generator-perf.cc
 * @brief Compares full and incremental evaluations of the same changing plate.
 */

#include "doctor-fixtures.h"
#include "surface-state.h"
#include "surface-topology.h"

#include <surface/doctor/doctor.h>
#include <surface/boolean/boolean-generator.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <exception>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;
using Clock = std::chrono::steady_clock;

/**
 * @brief Creates a labeled rectangular cutter at a fixed station.
 * @param index Cutter position in the model.
 * @param width Width along the row.
 * @return Immutable manifold tool.
 */
std::shared_ptr<const Mesh> Cutter(unsigned index, float width) {
    auto        mesh = std::make_shared<Mesh>();
    const float x    = 4 * index + 2;
    Solids::Box(*mesh, {x - width * .5f, -1, -1}, {x + width * .5f, 1, 2});
    LabelSurface(*mesh, index + 1);
    return mesh;
}

/**
 * @brief Times preview and selection transfer, excluding input creation and validation oracles.
 * @param generator Current evaluation state.
 * @param plate Common control model.
 * @param map Receives the full selection.
 * @param times Collected wall times in milliseconds.
 * @param cage Request a checked subdivision cage on each call.
 * @return Checked mesh snapshot for comparison.
 */
std::shared_ptr<Mesh> Measure(
    BooleanGenerator&    generator,
    const Mesh&          plate,
    BooleanMap&          map,
    std::vector<double>& times,
    bool                 cage) {
    const auto start = Clock::now();
    auto       mesh  = cage ? generator.PreviewCage(plate, &map) : generator.Preview(plate, &map);
    const auto stop  = Clock::now();
    times.push_back(std::chrono::duration<double, std::milli>(stop - start).count());
    RequireSurface(mesh != nullptr, "Preview failed");
    return mesh;
}

/**
 * @brief Alternates first position in the measurement order and checks exact results each time.
 * @param count Number of tools.
 * @param runs Odd number of measured iterations, following one warmup.
 * @param cage Include subdivision cage construction and validation.
 */
void Benchmark(unsigned count, unsigned runs, bool cage) {
    RequireSurface(
        count > 1 && count <= 64 && runs > 0 && runs % 2 == 1,
        "Expected 2 to 64 tools and an odd run count");
    Mesh plate;
    Solids::Box(plate, {0, -3, 0}, {4.f * count, 3, 1});
    LabelSurface(plate, 0);
    std::vector<std::shared_ptr<const Mesh>> tools;
    BooleanGenerator                         incremental;
    for (unsigned i = 0; i < count; ++i) {
        tools.push_back(Cutter(i, 2));
        incremental.Append(tools.back());
    }

    std::array<std::vector<double>, 3> samples;
    for (unsigned i = 0; i <= runs; ++i) {
        const float width = 1 + (i % 17) / 16.f;
        tools.back()      = Cutter(count - 1, width);
        RequireSurface(
            incremental.Replace(count - 1, tools.back(), XOS::TS::Boolean::A_NOT_B), "Replace");
        BooleanGenerator full;
        for (const auto& tool : tools) {
            full.Append(tool);
        }

        std::array<BooleanMap, 3>            maps;
        std::array<std::shared_ptr<Mesh>, 3> previews;
        for (unsigned stage : {i % 2, 1 - i % 2, 2u}) {
            auto& generator     = stage == 0 ? full : incremental;
            previews[stage]     = Measure(generator, plate, maps[stage], samples[stage], cage);
            const auto expected = stage == 2 ? 0 : stage == 0 || !i ? count : 1;
            RequireSurface(generator.Recomputed() == expected, "Incorrect prefix reuse");
        }

        const auto& mesh = *previews[0];
        CheckTopology(mesh, 0);
        const double expected = 24. * count - 4. * (count - 1) - 2 * width;
        RequireSurface(
            Doctor::Inspect(mesh).IsClean() &&
                std::abs(Solids::Volume(mesh) - expected) < expected * 2e-6 &&
                int64_t(mesh.VerticesCount()) - int64_t(mesh.EdgesCount()) +
                        int64_t(mesh.FacesCount()) ==
                    2 - 2 * int64_t(count),
            "Plate failed analytic checks");
        const auto state = SurfaceState(mesh);
        for (unsigned j : {1u, 2u}) {
            RequireSurface(
                SurfaceState(*previews[j]) == state && maps[0].faces_ == maps[j].faces_ &&
                    maps[0].seams_ == maps[j].seams_,
                "Cached result differs from full recomputation");
        }
    }
    std::printf("tools,iteration,full_ms,last_ms,repeat_ms\n");
    for (unsigned i = 1; i <= runs; ++i) {
        std::printf(
            "%u,%u,%.6f,%.6f,%.6f\n", count, i, samples[0][i], samples[1][i], samples[2][i]);
    }
    for (auto& times : samples) {
        std::sort(times.begin() + 1, times.end());
    }
    const auto median = 1 + runs / 2;
    std::fprintf(
        stderr,
        "%u tools, %u runs, medians %.6f, %.6f, %.6f ms, last edit %.2fx\n",
        count,
        runs,
        samples[0][median],
        samples[1][median],
        samples[2][median],
        samples[0][median] / samples[1][median]);
}

}

/**
 * @brief Runs the interactive plate benchmark.
 * @param argc Number of arguments.
 * @param argv Optional tool count, odd number of repetitions and --cage flag.
 * @return Zero on successful measurements and agreement.
 */
int main(int argc, char** argv) {
    try {
        Benchmark(
            argc > 1 ? std::stoul(argv[1]) : 8,
            argc > 2 ? std::stoul(argv[2]) : 31,
            argc > 3 && std::string_view(argv[3]) == "--cage");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
