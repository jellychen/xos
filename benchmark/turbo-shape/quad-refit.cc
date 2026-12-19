/**
 * @file quad-refit.cc
 * @brief Fits an existing all-quad layout, checking every input and output index.
 */

#include <soup/io/io.h>
#include <tris/quad.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <stdexcept>

namespace {
using namespace XOS::TS;

/**
 * @brief Refits an imported layout and exports only accepted, unchanged connectivity.
 * @param source Path to the high-resolution closed scan.
 * @param seed Path to the closed quad layout.
 * @param output New file for the checked candidate.
 * @return Zero on success or one for rejected geometry.
 */
int Run(const char* source, const char* seed, const char* output) {
    if (std::filesystem::exists(output)) {
        throw std::runtime_error("Output already exists");
    }
    const auto scan   = SoupIO::LoadFile(source);
    const auto layout = SoupIO::LoadFile(seed);
    if (!scan || !layout || !scan->Check() || !layout->Check()) {
        return 1;
    }
    auto input = Tris::MakeFromSoup(scan.get());
    if (!input) {
        return 1;
    }
    TrisQuad     converter(input);
    const auto   start  = std::chrono::steady_clock::now();
    const bool   ok     = converter.Refit(*layout);
    const auto&  report = converter.Report();
    const double ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    std::printf("status=%d ms=%.6f ", int(report.status_), ms);
    if (!ok) {
        return 1;
    }
    const auto result = converter.GetSoup();
    if (!result || result->FacesCount() != layout->FacesCount() ||
        !std::ranges::equal(result->FacesIndices().View(), layout->FacesIndices().View()) ||
        !std::ranges::equal(
            result->FacesVerticesCount().View(), layout->FacesVerticesCount().View())) {
        throw std::runtime_error("Layout changed during fitting");
    }
    const bool changed = !std::ranges::equal(result->Vertices().View(), layout->Vertices().View());
    std::printf("changed=%d faces=%zu\n", int(changed), result->FacesCount());
    if (!SoupIO::SaveFile(*result, output)) {
        throw std::runtime_error("Write failed");
    }
    return 0;
}
}

/**
 * @brief Runs the fixed-connectivity regression on two supplied files.
 * @param argc Number of arguments.
 * @param argv Input scan, seed layout and output paths.
 * @return Zero for an exported result, one for rejection and two for invalid arguments.
 */
int main(int argc, char** argv) {
    if (argc != 4) {
        return 2;
    }
    try {
        return Run(argv[1], argv[2], argv[3]);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 2;
    }
}
