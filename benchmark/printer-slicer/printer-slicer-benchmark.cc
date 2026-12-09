/**
 * @file
 * @brief Measures contour and full-path runtimes over generated mesh workloads.
 */

#include "fixtures.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <string_view>

namespace XOS::PrinterSlicer::Tests {

namespace {

/**
 * @brief Times a repeated slicing workload, including validation and indexing.
 * @param name Case label printed beside the measured result.
 * @param mesh Owned fixture outside the measurement window.
 * @param contoursOnly Whether to omit the wall and fill passes.
 * @param workers Worker selection, with zero selecting automatic.
 * @return True if the benchmark completes.
 */
bool Measure(std::string_view name, const Fixture& mesh, bool contoursOnly, std::size_t workers) {
    Pipeline pipeline;
    pipeline.options_.generate_toolpaths_ = !contoursOnly;
    pipeline.options_.workers_            = workers;
    std::array<double, 5> samples{};
    std::size_t           paths      = 0;
    std::size_t           layerCount = 0;
    std::size_t           unresolved = 0;
    for (auto& sample : samples) {
        const auto start  = std::chrono::steady_clock::now();
        auto       result = Slice(mesh.View(), pipeline);
        const auto end    = std::chrono::steady_clock::now();
        if (const auto* error = std::get_if<SliceError>(&result)) {
            std::cerr << error->message_ << '\n';
            return false;
        }
        sample             = std::chrono::duration<double, std::milli>(end - start).count();
        const auto& layers = std::get<std::vector<Layer>>(result);
        layerCount         = layers.size();
        paths              = 0;
        unresolved         = 0;
        for (const auto& layer : layers) {
            paths += layer.paths_.size();
            unresolved += layer.has_unresolved_walls_;
        }
    }
    std::sort(samples.begin(), samples.end());
    std::cout << name << (contoursOnly ? " contours" : " paths") << " workers=" << workers
              << " facets=" << mesh.triangles_.size() << " layers=" << layerCount
              << " paths=" << paths << " unresolved_layers=" << unresolved
              << " median_ms=" << std::fixed << std::setprecision(2) << samples[samples.size() / 2]
              << '\n';
    return true;
}

}

}

/**
 * @brief Benchmarks a coarse and a densely tessellated ring.
 * @param argc Argument count.
 * @param argv Arguments, with optional --million.
 * @return Process result for the benchmark runner.
 */
int main(int argc, char** argv) {
    using namespace XOS::PrinterSlicer::Tests;
    if (argc == 2 && std::string_view(argv[1]) == "--million") {
        const auto mesh = Tube(2048, 128, 30.0);
        return Measure("million", mesh, true, 0) && Measure("million", mesh, false, 0)
                   ? EXIT_SUCCESS
                   : EXIT_FAILURE;
    }
    if (argc != 1) {
        std::cerr << "Usage: printer_slicer_benchmark [--million]\n";
        return EXIT_FAILURE;
    }
    const auto coarse = Tube(128, 8, 30.0);
    const auto dense  = Tube(512, 64, 30.0);
    for (const auto workers : {1u, 0u}) {
        if (!Measure("coarse", coarse, true, workers) ||
            !Measure("coarse", coarse, false, workers) || !Measure("dense", dense, true, workers) ||
            !Measure("dense", dense, false, workers)) {
            return EXIT_FAILURE;
        }
    }
    return EXIT_SUCCESS;
}
