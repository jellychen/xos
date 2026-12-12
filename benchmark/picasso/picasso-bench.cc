/**
 * @file picasso-bench.cc
 * @brief Measures steady-state solid-source CPU compositing.
 */

#include "frame-picasso.h"
#include "components/picasso/geometry/flatten.h"
#include "components/picasso/geometry/path-geometry.h"
#include "components/picasso/geometry/rasterize.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace XOS::Picasso;

/**
 * @brief Benchmark raster size and translucent source-over color.
 */
constexpr int           kWidth      = 1280;
constexpr int           kHeight     = 720;
constexpr int           kIterations = 256;
constexpr std::uint32_t kSource     = 0x80402010;

/**
 * @brief Reports the middle and spread of independent timing batches.
 */
struct Timing {
    /**
     * @brief First quartile in nanoseconds per operation.
     */
    double lower_;

    /**
     * @brief Median in nanoseconds per operation.
     */
    double median_;

    /**
     * @brief Third quartile in nanoseconds per operation.
     */
    double upper_;
};

/**
 * @brief Extracts sample quartiles in nanoseconds per operation.
 * @param samples Independent measured durations.
 * @return Ordered quartiles.
 */
Timing Summarize(auto samples) {
    std::ranges::sort(samples);
    return {
        samples[samples.size() / 4], samples[samples.size() / 2], samples[3 * samples.size() / 4]};
}

/**
 * @brief Reports batch statistics without hiding variation below a microsecond.
 * @param name Benchmark phase.
 * @param timing Timing quartiles in nanoseconds.
 */
void Report(const char* name, Timing timing) {
    std::cout << name << " | " << timing.median_ / 1000.0 << " us/op | Q1..Q3 "
              << timing.lower_ / 1000.0 << ".." << timing.upper_ / 1000.0 << " us/op" << '\n';
}

/**
 * @brief Times one operation after a fixed cache-pressure pass outside the timed interval.
 * @param draw Work included in each sample.
 * @param arena Initialized memory touched at one byte per 64-byte cache line.
 * @return Timing quartiles without subtracting clock overhead.
 */
Timing MeasureAfterSweep(const auto& draw, std::span<const std::uint8_t> arena) {
    using Clock = std::chrono::steady_clock;
    std::array<double, 9>        samples{};
    const volatile std::uint8_t* probe = arena.data();
    for (auto& sample : samples) {
        for (std::size_t i = 0; i < arena.size(); i += 64) {
            static_cast<void>(probe[i]);
        }
        const auto start = Clock::now();
        draw();
        sample = std::chrono::duration<double, std::nano>(Clock::now() - start).count();
    }
    return Summarize(samples);
}

/**
 * @brief Collects five timed samples after warming the drawing implementation.
 * @param draw Callable that composites the full rectangle once.
 * @param iterations Number of calls per sample.
 * @return Quartiles in nanoseconds per draw.
 */
Timing Measure(const auto& draw, int iterations = kIterations) {
    using Clock = std::chrono::steady_clock;
    std::array<double, 5> samples{};
    for (int iteration = 0; iteration < 16; ++iteration) {
        draw();
    }
    for (double& sample : samples) {
        const auto start = Clock::now();
        for (int iteration = 0; iteration < iterations; ++iteration) {
            draw();
        }
        sample =
            std::chrono::duration<double, std::nano>(Clock::now() - start).count() / iterations;
    }
    return Summarize(samples);
}

/**
 * @brief Measures complete raster writes and the cost of reading their output immediately.
 */
void MeasureRasterWrites() {
    Image                image(kWidth, kHeight);
    Canvas               canvas(image);
    std::array<Paint, 3> paints;
    for (int i = 0; i < 3; ++i) {
        const std::array<ColorStop, 3> stops{
            {{0, 0xff204090}, {0.25, i == 2 ? 0xff22bce0u : 0xffe0bc22u}, {1, 0xff2177cc}}
        };
        const auto end = i == 1 ? Point{0, kHeight} : Point{kWidth, 0};
        paints[i].SetGradient(Gradient::Linear({}, end, stops));
        paints[i].SetOperator(BlendOperator::SOURCE);
    }
    int frame = 0;
    Report(
        "Horizontal gradient",
        Measure([&] { canvas.DrawRect(0, 0, kWidth, kHeight, paints[0]); }, 96));
    Report(
        "Vertical gradient",
        Measure([&] { canvas.DrawRect(0, 0, kWidth, kHeight, paints[1]); }, 96));
    Report(
        "Alternating horizontal gradients",
        Measure([&] { canvas.DrawRect(0, 0, kWidth, kHeight, paints[2 * (frame++ % 2)]); }, 96));

    /**
     * @brief Replaces the full image, changing every pixel on successive draws.
     */
    const auto clear = [&] { canvas.Clear(frame++ % 2 ? 0xff98245bu : 0xff285bacu); };
    Report("Alternating clear", Measure(clear, 96));
    std::uint64_t checksum = 0;
    Report(
        "Alternating clear and complete readback",
        Measure(
            [&] {
                clear();
                for (auto pixel : std::as_const(image).Pixels()) {
                    checksum += pixel;
                }
            },
            96));
    std::cout << "Observed pixel sum " << checksum << '\n';
}

/**
 * @brief Times path construction and antialiased stroking while one cubic control point moves.
 */
void MeasureDynamicDashes() {
    Image  image(kWidth, kHeight);
    Canvas canvas(image);
    for (const auto pattern : {
             std::array{ 2.0, 2.0},
             std::array{12.0, 6.0}
    }) {
        StrokeStyle stroke;
        stroke.width_       = 4.0;
        stroke.miter_limit_ = 4.0;
        stroke.dashes_      = pattern;
        Paint ink;
        ink.SetStrokeStyle(stroke);
        ink.SetStyle(PaintStyle::STROKE);
        ink.SetColor(0xffffffff);
        ink.SetAntialias(true);

        int frame = 0;

        /**
         * @brief Builds and strokes the next geometry in the 256-frame cycle.
         */
        const auto draw = [&] {
            Path curve;
            curve.MoveTo({80.25, 40.5});
            curve.CubicTo({680.5 + (frame++ % 256) * 0.25, 25}, {1100, 710}, {300.5, 650.25});
            curve.CubicTo({5, 400}, {50.5, 180.5}, {80.25, 40.5});
            curve.Close();
            canvas.Draw(curve, ink);
        };
        Report(
            pattern[0] == 2.0 ? "Changing AA cubic, 2/2 dash" : "Changing AA cubic, 12/6 dash",
            Measure(draw, 96));
    }
}

/**
 * @brief Measures translated cubic coverage and integer set operations with fixed and varying
 * inputs.
 */
void MeasureCurvesAndRegions() {
    constexpr std::array firstRects{
        PixelRect{ 10,  20, 350, 240},
        PixelRect{ 80, 190, 420, 480},
        PixelRect{510, 115, 916, 599}
    };
    constexpr std::array secondRects{
        PixelRect{192,  32,  530, 489},
        PixelRect{405, 306,  830, 702},
        PixelRect{700,  45, 1060, 150}
    };
    std::array<Path, 32>   paths;
    std::array<Region, 32> first;
    std::array<Region, 32> second;
    for (int i = 0; i < 32; ++i) {
        const double bend = i * 0.375;
        paths[i].MoveTo({80.25, 40.5});
        paths[i].CubicTo({680.5 + bend, 25}, {1100, 710 - bend}, {300.5, 650.25});
        paths[i].CubicTo({5, 400}, {50.5, 180.5}, {80.25, 40.5});
        paths[i].Close();
        first[i]  = Region(firstRects).Translated(i, 0);
        second[i] = Region(secondRects).Translated(-i, 0);
    }
    const std::array     dashes{15.5, 11.0};
    std::array<Paint, 3> paints;
    for (auto& paint : paints) {
        paint.SetColor(58, 130, 193);
    }
    paints[1].SetStyle(PaintStyle::STROKE);
    paints[1].SetStrokeWidth(2.5);
    paints[2].SetStyle(PaintStyle::STROKE);
    paints[2].SetStrokeStyle({.width_ = 2.5, .dashes_ = dashes, .dash_offset_ = 6});
    constexpr std::array operations{
        PathOperation::INTERSECTION, PathOperation::UNION, PathOperation::XOR};
    constexpr std::array pathLabels{"Cubic AA fill", "Cubic AA stroke", "Cubic AA dashed stroke"};
    constexpr std::array regionLabels{"Region intersection", "Region union", "Region XOR"};
    Image                image(kWidth, kHeight);
    Canvas               canvas(image);

    for (const unsigned mask : {0u, 31u}) {
        std::cout << (mask ? "Cycling 32 geometries" : "Repeated geometry") << '\n';
        for (unsigned i = 0; i < paints.size(); ++i) {
            unsigned phase = 0;
            Report(
                pathLabels[i],
                Measure(
                    [&] {
                        canvas.Draw(paths[phase & mask], {double(phase % 16), 0}, paints[i]);
                        ++phase;
                    },
                    128));
        }
        for (unsigned i = 0; i < operations.size(); ++i) {
            unsigned phase = 0;
            Region   output;
            Report(
                regionLabels[i],
                Measure(
                    [&] {
                        const auto key = phase++ & mask;
                        output         = first[key].Combine(second[key], operations[i]);
                    },
                    8192));
            if (output.IsEmpty()) {
                std::abort();
            }
        }
    }
}

/**
 * @brief Checks every damage update, including the phase wrap, against a full redraw before timing.
 * @return Success on pixel equality, or failure if any retained output differs.
 */
int MeasureDashboardDamage() {
    Benchmark::PicassoFrame retained;
    Benchmark::PicassoFrame full;
    unsigned                previous = 15;
    Benchmark::DrawFrame(retained, Benchmark::Scene::DASHBOARD, previous);
    for (unsigned phase = 0; phase < 16; ++phase) {
        retained.DrawDashboardDamage(previous, phase);
        Benchmark::DrawFrame(full, Benchmark::Scene::DASHBOARD, phase);
        if (!std::ranges::equal(retained.Pixels(), full.Pixels())) {
            std::cerr << "Damage redraw differs at phase " << phase << '\n';
            return EXIT_FAILURE;
        }
        previous = phase;
    }
    Report("Retained dashboard, two damaged rows", Measure([&] {
               const auto phase = (previous + 1) % 16;
               retained.DrawDashboardDamage(previous, phase);
               previous = phase;
           }));
    return EXIT_SUCCESS;
}

/**
 * @brief Measures geometry construction separately from coverage and color filtering.
 * @param withPressure Include single-operation timings after a 64 MiB memory sweep.
 * @details Each stage uses stable inputs and uncached geometry. Shading and blur use
 * preallocated image targets. Blur includes the filter's internal scratch allocations.
 */
void MeasureStages(bool withPressure) {
    const std::vector<std::uint8_t> arena(withPressure ? 64u * 1024u * 1024u : 0u, 0xa5);
    Path                            subject;
    for (int i = 0; i < 8; ++i) {
        const double x = i * 24.0;
        if (i == 0) {
            subject.MoveTo({x, 32});
        }
        subject.CubicTo({x + 6, 2}, {x + 16, 60}, {x + 24, 32});
    }
    subject.LineTo({192, 96});
    subject.LineTo({0, 96});
    subject.Close();
    const auto       overlap    = TransformPath(subject, {.tx_ = 11.5, .ty_ = 5.25});
    const auto       distant    = TransformPath(subject, {.tx_ = 256.0});
    constexpr auto   kRule      = FillRule::WINDING;
    constexpr auto   kOp        = PathOperation::INTERSECTION;
    constexpr double kTolerance = 0.1;
    std::size_t      observed   = 0;

    /**
     * @brief Prints median per-operation latency on the selected fixture.
     * @param name Operation reported by the benchmark.
     * @param action Work included in the timed interval.
     * @param count Number of operations per sample.
     */
    const auto report = [&](const char* name, const auto& action, int count) {
        Report(name, Measure(action, count));
        if (!arena.empty()) {
            std::cout << "After 64 MiB sweep | ";
            Report(name, MeasureAfterSweep(action, arena));
        }
    };
    const auto combined = subject.Combine(overlap, kOp);
    report(
        "Hit test on boolean result", [&] { observed += combined.Contains({40.5, 60.5}); }, 1024);
    report(
        "Flatten cubics",
        [&] { observed += Detail::FlattenPath(subject, kTolerance).front().points_.size(); },
        512);
    report(
        "Tessellate intersection",
        [&] {
            observed += Detail::Tessellate(subject, &overlap, kOp, kRule, kRule, kTolerance).size();
        },
        128);
    report(
        "Boolean intersection",
        [&] { observed += CombinePaths(subject, overlap, kOp).Commands().size(); },
        128);
    report(
        "Disjoint intersection",
        [&] { observed += CombinePaths(subject, distant, kOp).Commands().size(); },
        128);
    report(
        "Path to gray coverage",
        [&] {
            Detail::RasterizePath(
                subject,
                {0, 0, 256, 128},
                kRule,
                Antialias::GRAY,
                kTolerance,
                &observed,
                [](void* counter, Detail::RasterBounds, unsigned coverage) {
                    *static_cast<std::size_t*>(counter) += coverage;
                });
        },
        128);

    Image source(320, 180);
    Image target(320, 180);
    for (std::size_t i = 0; i < source.Pixels().size(); ++i) {
        const auto alpha   = static_cast<std::uint32_t>(i % 256);
        source.Pixels()[i] = (alpha << 24) | ((alpha / 2) << 16) | ((alpha / 3) << 8) | (alpha / 7);
    }
    const auto         grayscale  = ColorFilter::Grayscale();
    const auto         invert     = ColorFilter::Invert();
    const auto         saturation = ColorFilter::Saturation(1.25);
    const GaussianBlur exact(3.0, BlurQuality::EXACT);
    const GaussianBlur fast(3.0, BlurQuality::FAST);
    /*
     * The embedded display transfer includes format conversion and preserves
     * the caller's row padding. Report end-to-end image acquisition separately.
     */
    const auto                stride = static_cast<std::size_t>(source.Width()) * 2 + 3;
    std::vector<std::uint8_t> storage(stride * source.Height() + 1);
    const PixelBuffer         display{
        std::span(storage).subspan(1),
        source.Width(),
        source.Height(),
        stride,
        PixelFormat::RGB565};
    report("RGB565 display export", [&] { source.CopyTo(display); }, 256);
    report(
        "RGB565 image import",
        [&] {
            auto image = Image::FromPixels(display);
            if (image->Width() != source.Width()) {
                std::abort();
            }
        },
        256);
    report("Grayscale", [&] { grayscale.Apply(source, target); }, 128);
    report("Invert", [&] { invert.Apply(source, target); }, 128);
    report("Saturation", [&] { saturation.Apply(source, target); }, 64);
    report("Gaussian exact", [&] { exact.Apply(source, target); }, 16);
    report("Gaussian fast", [&] { fast.Apply(source, target); }, 16);
    std::cout << "Observed geometry and coverage " << observed << '\n';
}

}

/**
 * @brief Measures ARGB32 source-over on an untransformed CPU target.
 * @param argc Number of command-line arguments.
 * @param argv Optional workload selector or cache pressure flag.
 * @return Process status.
 */
int main(int argc, char* argv[]) {
    if (argc == 2 && std::string_view(argv[1]) == "--raster-writes") {
        MeasureRasterWrites();
        return EXIT_SUCCESS;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--dynamic-dashes") {
        MeasureDynamicDashes();
        return EXIT_SUCCESS;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--curves-regions") {
        MeasureCurvesAndRegions();
        return EXIT_SUCCESS;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--dirty-dashboard") {
        return MeasureDashboardDamage();
    }
    const bool withPressure = argc == 2 && std::string_view(argv[1]) == "--cache";
    if (argc != 1 && !withPressure) {
        std::cerr << "Usage: picasso_bench [--cache | --dirty-dashboard | --curves-regions | "
                     "--dynamic-dashes | --raster-writes]\n";
        return EXIT_FAILURE;
    }
    Image image(kWidth, kHeight);
    Paint paint;
    paint.SetColor(kSource);
    /**
     * @brief Draws the timed translucent rectangle into the native target.
     */
    auto drawNative = [&image, &paint] { Canvas(image).DrawRect(0, 0, kWidth, kHeight, paint); };
    std::cout << std::fixed << std::setprecision(3);
    Report("Picasso 1280x720 translucent ARGB32 rectangle", Measure(drawNative));
    MeasureStages(withPressure);
    return EXIT_SUCCESS;
}
