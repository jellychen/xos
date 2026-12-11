/**
 * @file frame-bench.cc
 * @brief End-to-end frame timing and pixel comparison on CPU raster surfaces.
 */

#include "frame-picasso.h"

#include "frame-skia.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {

using namespace XOS::Picasso::Benchmark;

/**
 * @brief Times an entire animation cycle and returns average frame latency for that sample.
 * @param target CPU renderer adapter.
 * @param scene Workload to draw.
 * @return Microseconds per fully drawn frame.
 */
double MeasureFrames(auto& target, Scene scene) {
    using Clock                = std::chrono::steady_clock;
    constexpr unsigned kFrames = 128;
    const auto         start   = Clock::now();
    for (unsigned frame = 0; frame < kFrames; ++frame) {
        DrawFrame(target, scene, frame);
    }
    return std::chrono::duration<double, std::micro>(Clock::now() - start).count() / kFrames;
}

/**
 * @brief Compares rendered outputs and reports median full-frame costs.
 * @param name Short workload label.
 * @param scene Workload selector.
 * @param picasso Picasso raster adapter.
 * @param skia Skia raster adapter.
 * @return Median frame durations for Picasso and Skia in order.
 */
std::array<double, 2>
CompareFrames(const char* name, Scene scene, PicassoFrame& picasso, SkiaFrame& skia) {
    int                maxError   = 0;
    std::uint64_t      totalError = 0;
    constexpr unsigned kPhases    = 16;
    for (unsigned phase = 0; phase < kPhases; ++phase) {
        DrawFrame(picasso, scene, phase);
        DrawFrame(skia, scene, phase);
        for (int y = 0; y < kFrameHeight; ++y) {
            const auto reference = skia.Row(y);
            const auto actual =
                picasso.Pixels().subspan(static_cast<std::size_t>(y) * kFrameWidth, kFrameWidth);
            for (std::size_t x = 0; x < actual.size(); ++x) {
                for (unsigned channel = 0; channel < 32; channel += 8) {
                    const int a     = (actual[x] >> channel) & 255;
                    const int b     = (reference[x] >> channel) & 255;
                    const int error = std::abs(a - b);
                    maxError        = std::max(maxError, error);
                    totalError += error;
                }
            }
        }
    }

    constexpr std::size_t        kBatches = 11;
    constexpr auto               middle   = kBatches / 2;
    std::array<double, kBatches> native{};
    std::array<double, kBatches> reference{};
    for (std::size_t i = 0; i < native.size(); ++i) {
        /*
         * Alternate sample order so a sustained renderer is not always measured first.
         */
        if (i % 2 == 0) {
            native[i]    = MeasureFrames(picasso, scene);
            reference[i] = MeasureFrames(skia, scene);
        } else {
            reference[i] = MeasureFrames(skia, scene);
            native[i]    = MeasureFrames(picasso, scene);
        }
    }
    std::ranges::sort(native);
    std::ranges::sort(reference);
    const double meanError =
        static_cast<double>(totalError) / (kFrameWidth * kFrameHeight * 4 * kPhases);
    std::cout << name << " | Picasso " << native[middle] << " us/frame | Skia " << reference[middle]
              << " us/frame | Skia/Picasso " << reference[middle] / native[middle]
              << "x | max byte delta " << maxError << " | mean " << meanError << '\n';
    return {native[middle], reference[middle]};
}

}

/**
 * @brief Runs and reports the complete CPU animation fixtures.
 * @param argc Number of CLI arguments.
 * @param argv Optional --require-3x, --require-10x or --require-dashboard-3x enforcement.
 * @return Nonzero on invalid arguments or unmet floors when enforcement is enabled.
 */
int main(int argc, char* argv[]) {
    const bool enforce       = argc == 2 && std::string_view(argv[1]) == "--require-10x";
    const bool dashboardOnly = argc == 2 && std::string_view(argv[1]) == "--require-dashboard-3x";
    const bool allThree      = argc == 2 && std::string_view(argv[1]) == "--require-3x";
    if (argc != 1 && !enforce && !allThree && !dashboardOnly) {
        std::cerr << "Usage: picasso_frame_bench [--require-3x | --require-10x | "
                     "--require-dashboard-3x]\n";
        return 2;
    }
    PicassoFrame picasso;
    SkiaFrame    skia;
    std::cout << std::fixed << std::setprecision(3);
    const auto dashboard = CompareFrames("Dashboard", Scene::DASHBOARD, picasso, skia);
    if (dashboardOnly) {
        return dashboard[1] >= 3 * dashboard[0] ? 0 : 1;
    }
    const auto   vector    = CompareFrames("Vector view", Scene::VECTOR_VIEW, picasso, skia);
    const auto   grid      = CompareFrames("Image grid", Scene::IMAGE_GRID, picasso, skia);
    const double native    = dashboard[0] + vector[0] + grid[0];
    const double reference = dashboard[1] + vector[1] + grid[1];
    std::cout << "Equal-frame aggregate | Picasso " << native << " us | Skia " << reference
              << " us | Skia/Picasso " << reference / native << "x\n";
    const double floor = enforce ? 10 : 3;
    if ((enforce || allThree) && (dashboard[1] < floor * dashboard[0] ||
                                  vector[1] < floor * vector[0] || grid[1] < floor * grid[0])) {
        std::cerr << "At least one complete frame workload is below " << floor << "x.\n";
        return 1;
    }
    return 0;
}
