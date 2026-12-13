/**
 * @file pixel-tests.cc
 * @brief Offscreen GPU geometry, state and pixel regression checks.
 */

#include "pixel-tests.h"
#include "../binary-fixture.h"
#include "../../../components/picasso/effect/image-effects.h"
#include "../../../components/picasso/xpu/picasso-xpu.h"
#include "../../../components/picasso/core/canvas.h"
#include "../../../components/picasso/xpu/core/feather.h"
#include "../../../components/picasso/geometry/stroke.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <numbers>
#include <random>
#include <climits>
#include "../../../components/picasso/core/composite.h"
#include <stdexcept>

namespace {

using namespace XOS::Picasso::Xpu;
namespace CPU = XOS::Picasso;

/**
 * @brief Keep checks active in optimized builds.
 * @param condition Expected invariant.
 * @param message Diagnostic on failure.
 * @throws std::runtime_error On a failed invariant.
 */
void Check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Test row padding, source-over order and incremental attachment loads.
 * @param host Native context borrowed through this test.
 * @throws std::runtime_error On a pixel mismatch.
 */
void CheckPixels(const HostContext& host) {
    /*
     * Odd dimensions force padding in the target and staging buffer.
     */
    Canvas canvas(67, 31, host);
    Paint  paint;
    paint.SetColor(255, 0, 0, 128);
    canvas.Clear(0xff0000ff);
    canvas.DrawRect(2, 3, 5, 7, paint);
    canvas.Flush();
    canvas.DrawRect(4, 5, 5, 7, paint);
    const auto pixels = canvas.Readback();
    Check(pixels->Row(3)[2] == 0xff80007f, "first source-over");
    Check(pixels->Row(5)[4] == 0xffc0003f, "second source-over");
    Check(pixels->Row(30)[66] == 0xff0000ff, "bottom right");

    /*
     * Apply a transform when establishing the clip, then change it before drawing.
     */
    canvas.Clear();
    canvas.Save();
    canvas.Concat({1, 0, 0, 1, 7, 2});
    CPU::Path clip;
    clip.AddRectangle({2, 1}, 10, 9);
    canvas.Clip(clip);
    canvas.ResetTransform();
    canvas.DrawRect(0, 0, 67, 31, paint);
    Check(canvas.Restore() && !canvas.Restore() && !canvas.HasClip(), "state stack");
    const auto clipped = canvas.Readback();
    Check(
        clipped->Row(3)[9] == 0x80800000 && clipped->Row(3)[8] == 0 && clipped->Row(12)[9] == 0,
        "device-space clip");

    /*
     * Force repeated slot reuse and non-inline buffers without intermediate waits.
     */
    for (int i = 0; i < 12; ++i) {
        canvas.Clear();
        for (int j = 0; j < 300; ++j) {
            canvas.DrawRect(j % 60, j / 60, 1, 1, paint);
        }
        canvas.Flush();
    }
    canvas.Wait();
    Check(canvas.Readback()->Row(4)[59] == 0x80800000, "stream reuse");
}

/**
 * @brief Verify source-over paint ignores pen geometry and uses the saved device clip.
 * @param host Host queue or automatic adapter.
 * @throws std::runtime_error On incorrect color, clip or draw order.
 */
void CheckPaint(const HostContext& host) {
    Canvas canvas(37, 23, host);
    Paint  paint;
    paint.SetColor(0xff0000ff);
    canvas.DrawPaint(paint);
    CPU::Path clip;
    clip.AddRectangle({2, 3}, 10, 9);
    canvas.Clip(clip);
    canvas.Concat({1, 0, 0, 1, 100, 100});
    paint.SetColor(0xffff0000);
    paint.SetOpacity(128);
    paint.SetStyle(CPU::PaintStyle::STROKE);
    canvas.DrawPaint(paint);
    const auto pixels = canvas.Readback();
    Check(
        pixels->Row(3)[2] == 0xff80007f && pixels->Row(11)[11] == 0xff80007f &&
            pixels->Row(3)[1] == 0xff0000ff && pixels->Row(12)[2] == 0xff0000ff,
        "Device-space paint coverage");
}

/**
 * @brief Exercise both windings across the stack storage threshold and odd triangle counts.
 * @param host Host queue or automatic adapter.
 * @throws std::runtime_error On a missing triangle, overlap or interpolated edge.
 */
void CheckDenseContours(const HostContext& host) {
    Canvas canvas(67, 53, host);
    Paint  paint;
    paint.SetColor(255, 255, 255, 128);
    for (int count : {95, 96, 97, 192, 513}) {
        for (int direction : {-1, 1}) {
            /*
             * Dense contours stress joins that coincide with pixel centers.
             */
            CPU::Path path;
            for (int i = 0; i < count; ++i) {
                const double     angle = direction * 2 * std::numbers::pi * i / count;
                const CPU::Point point{33 + 21 * std::cos(angle), 26 + 21 * std::sin(angle)};
                if (i == 0) {
                    path.MoveTo(point);
                } else {
                    path.LineTo(point);
                }
            }
            path.Close();
            std::vector<Detail::Instance> mesh;
            const Detail::TriangleStream  stream{mesh, 2.0 / 67, -2.0 / 53, 0xffffffff};
            const int                     vertices =
                Detail::AppendTriangles(stream, path, CPU::FillRule::WINDING, 0.1, true);
            Check(vertices > 0 && mesh.size() * 3 == std::size_t(vertices), "Dense triangle count");
            Check(
                std::ranges::any_of(
                    mesh, [](const auto& triangle) { return triangle.coverage_ != 0xffffffffu; }),
                "Dense contour lost its feather");
            for (bool smooth : {false, true}) {
                canvas.Clear();
                paint.SetAntialias(smooth);
                canvas.Draw(path, paint);
                const auto pixels = canvas.Readback();
                /*
                 * Semitransparency exposes duplicate fragments along shared diagonals.
                 */
                for (int y = 0; y < 53; ++y) {
                    for (int x = 0; x < 67; ++x) {
                        const auto alpha    = pixels->Row(y)[x] >> 24;
                        const auto distance = std::hypot(x - 32.5, y - 25.5);
                        if (alpha > 128 || (!smooth && alpha && alpha != 128)) {
                            std::fprintf(
                                stderr,
                                "dense contour n=%d direction=%d aa=%d x=%d y=%d alpha=%u\n",
                                count,
                                direction,
                                smooth,
                                x,
                                y,
                                unsigned(alpha));
                        }
                        Check(
                            alpha <= 128 && (smooth || alpha == 0 || alpha == 128),
                            "Dense contour overlap");
                        Check(distance >= 20 || alpha == 128, "Dense contour crack");
                        Check(distance <= 22 || alpha == 0, "Dense contour exterior");
                    }
                }
            }
        }
    }
}

/**
 * @brief Check diagonal ties on both sides of a self-intersection.
 * @param host Native queue or automatic selection.
 * @throws std::runtime_error When shared edge pixels belong to the wrong side.
 */
void CheckBinaryCenters(const HostContext& host) {
    CPU::Path path;
    path.MoveTo({3, 3});
    path.LineTo({60, 60});
    path.LineTo({60, 3});
    path.LineTo({3, 60});
    Paint paint;
    paint.SetColor(0xffffffff);
    paint.SetAntialias(false);
    CPU::Image expected(64, 64);
    Canvas     reference(expected);
    Canvas     canvas(64, 64, host);
    reference.Clear();
    reference.Draw(path, paint);
    canvas.Draw(path, paint);
    const auto actual = canvas.Readback();
    /*
     * Include the crossing row where both intervals meet at one sample.
     */
    for (int y = 0; y < 64; ++y) {
        Check(std::ranges::equal(actual->Row(y), expected.Row(y)), "Binary diagonal tie");
    }
}

/**
 * @brief Compare the GPU coverage mask to independent Picasso area integration.
 * @param host Native context borrowed through this test.
 * @param path User-space geometry.
 * @param rule Contour rule.
 * @param stroke Whether to draw the pen outline.
 * @param feather Whether interpolation is expected near sloping edges.
 * @return True when the independent area integration limits hold.
 * @throws std::runtime_error On invalid mesh or premultiplication.
 */
bool CheckCoverage(
    const HostContext& host,
    const CPU::Path&   path,
    CPU::FillRule      rule,
    bool               stroke,
    bool               feather) {
    /*
     * Use white on transparent so every channel directly represents coverage.
     */
    CPU::Image  expected(67, 53);
    CPU::Canvas reference(expected);
    CPU::Paint  source;
    source.SetColor(0xffffffff);
    source.SetFillRule(rule);
    if (stroke) {
        source.SetStyle(CPU::PaintStyle::STROKE);
    }
    reference.Clear();
    reference.Draw(path, source);

    /*
     * Pixel checks alone cannot distinguish interpolated strips from analytic runs.
     */
    std::vector<Detail::Instance> mesh;
    const auto geometry = stroke ? CPU::Detail::BuildStrokeOutline(path, {}, 0.1, true) : path;
    const Detail::TriangleStream stream{mesh, 2.0 / 67, -2.0 / 53, 0xffffffff};
    Check(Detail::AppendTriangles(stream, geometry, rule, 0.1, true) > 0, "Empty geometry");
    Check(
        std::ranges::any_of(
            mesh, [](const auto& triangle) { return triangle.coverage_ != 0xffffffffu; }),
        "Missing feather coverage");

    Canvas canvas(67, 53, host);
    canvas.Draw(path, source);
    const auto pixels = canvas.Readback();

    /*
     * Reject interior cracks and excessively wide ramps even when total area agrees.
     */
    int peak = 0, total = 0, partial = 0;
    for (int y = 0; y < 53; ++y) {
        for (int x = 0; x < 67; ++x) {
            const auto pixel = pixels->Row(y)[x];
            const int  alpha = int(pixel >> 24);
            const int  delta = std::abs(alpha - int(expected.Row(y)[x] >> 24));
            if (delta > 64) {
                std::fprintf(
                    stderr,
                    "Coverage mismatch (%d,%d) alpha=%d expected=%d\n",
                    x,
                    y,
                    alpha,
                    int(expected.Row(y)[x] >> 24));
            }
            peak = std::max(peak, delta);
            total += delta;
            partial += alpha > 0 && alpha < 255;
            Check(pixel == 0x01010101u * alpha, "premultiplication");
        }
    }
    std::printf("coverage peak=%d total=%d partial=%d\n", peak, total, partial);
    return feather ? partial > 0 && peak <= 64 && total <= 2500 : peak <= 1;
}

/**
 * @brief Exercise overlapping input, holes, extreme coordinates and transparent replacement.
 * @param host Host API and optional external context.
 * @throws std::runtime_error When a CPU or device sample disagrees with membership.
 */
void CheckRegions(const HostContext& host) {
    CPU::Image   image(67, 53);
    Canvas       cpu(image), gpu(67, 53, host);
    std::mt19937 random(1729);
    for (int pass = 0; pass < 64; ++pass) {
        const auto makeRegion = [&]() {
            std::array<CPU::PixelRect, 24> rectangles;
            for (auto& rect : rectangles) {
                const int x = int(random() % 88) - 11, y = int(random() % 70) - 9;
                rect = {x, y, x + int(random() % 23), y + int(random() % 18)};
            }
            return CPU::Region(rectangles);
        };
        const auto region = makeRegion(), mask = makeRegion(), damage = makeRegion();
        const int  dx = pass % 11 - 5, dy = pass % 9 - 4;
        const bool clipped = pass % 3 != 0;
        Paint      paint;
        paint.SetColor(0x80800000);
        if (pass % 2) {
            paint.SetOperator(CPU::BlendOperator::SOURCE);
        }
        for (auto* canvas : {&cpu, &gpu}) {
            canvas->Clear(0xff0000ff);
            canvas->Save();
            if (clipped) {
                canvas->Clip(mask);
            }
            canvas->SetTransform({.tx_ = double(dx), .ty_ = double(dy)});
            canvas->DrawRegion(region, paint);
            canvas->Clear(damage, 0);
            Check(canvas->Restore(), "Region restore");
            canvas->DrawRegion(CPU::Region({INT_MIN, 50, INT_MAX, INT_MAX}), paint);
        }
        const auto result = gpu.Readback();
        for (int y = 0; y < 53; ++y) {
            for (int x = 0; x < 67; ++x) {
                const bool visible  = !clipped || mask.Contains(x, y);
                unsigned   expected = 0xff0000ff;
                if (visible && region.Contains(x - dx, y - dy)) {
                    expected = pass % 2 ? 0x80800000 : 0xff80007f;
                }
                if (visible && damage.Contains(x, y)) {
                    expected = 0;
                }
                if (y >= 50) {
                    expected =
                        pass % 2 ? 0x80800000
                                 : CPU::Detail::CompositePixel(
                                       expected, 0x80800000, 255, CPU::BlendOperator::SOURCE_OVER);
                }
                Check(image.Row(y)[x] == expected, "CPU region membership");
                Check(result->Row(y)[x] == expected, "GPU region membership");
            }
        }
    }
    /*
     * Exercise cache hits, recoloring, pending clears and ordered mixed batches.
     */
    std::vector<CPU::PixelRect> cells;
    for (int y = 0; y < 50; y += 3) {
        for (int x = 0; x < 65; x += 3) {
            cells.push_back({x, y, x + 2, y + 2});
        }
    }
    const CPU::Region grid(cells);
    for (int pass = 0; pass < 4; ++pass) {
        for (auto* canvas : {&cpu, &gpu}) {
            Paint ink;
            ink.SetColor(pass < 2 ? 0x80800000 : 0xff00ff00);
            canvas->Clear();
            canvas->DrawRegion(grid, ink);
            if (pass == 3) {
                canvas->DrawRect(0, 0, 5, 4, ink);
                canvas->Save();
                canvas->Clip(grid);
                canvas->DrawRect(2, 2, 40, 37, ink);
                CPU::Path path;
                path.AddRectangle({8, 4}, 13, 12);
                ink.SetAntialias(false);
                canvas->Draw(path, ink);
                Check(canvas->Restore(), "Cached clip restore");
                canvas->Clear(CPU::Region({11, 2, 46, 44}), 0);
            }
        }
        const auto result = gpu.Readback();
        for (int y = 0; y < 53; ++y) {
            Check(
                std::ranges::equal(result->Row(y), image.Row(y)), "Retained region or mixed batch");
        }
    }
    std::printf("region_membership=64 cpu_gpu_pixels=%d\n", 64 * 67 * 53);
}

/**
 * @brief Compare every premultiplied channel, including pixels outside the crop.
 * @param cpu Reference raster.
 * @param gpu Canvas to synchronize and read.
 * @param trial Deterministic case index for reproducing mismatches.
 * @param limit Maximum permitted per-channel difference.
 * @return Maximum observed difference.
 * @throws std::runtime_error On incorrect coverage, composition or readback.
 */
unsigned CheckEffectFrame(const CPU::Image& cpu, Canvas& gpu, int trial, unsigned limit) {
    const auto result = gpu.Readback();
    unsigned   peak   = 0;
    for (int y = 0; y < cpu.Height(); ++y) {
        const auto expected = cpu.Row(y);
        const auto actual   = result->Row(y);
        for (int x = 0; x < cpu.Width(); ++x) {
            for (unsigned shift = 0; shift < 32; shift += 8) {
                const int a = (actual[x] >> shift) & 255;
                const int b = (expected[x] >> shift) & 255;
                peak        = std::max(peak, unsigned(std::abs(a - b)));
            }
            if (peak > limit) {
                std::fprintf(
                    stderr,
                    "effect=%d at (%d,%d) cpu=%08x gpu=%08x delta=%u\n",
                    trial,
                    x,
                    y,
                    expected[x],
                    actual[x],
                    peak);
                throw std::runtime_error("Layer pixel mismatch");
            }
        }
    }
    return peak;
}

/**
 * @brief Check translated masks, cache invalidation and uncached sampled effects.
 * @param host Offscreen device or caller-supplied context.
 * @throws std::runtime_error If a retained plane or direct filter differs from CPU pixels.
 */
void CheckImageFilters(const HostContext& host) {
    /*
     * A nonaligned image above the retention threshold exposes partial
     * SIMD tiles. The same allocation alternates between sparse and dense data.
     */
    constexpr int kWidth = 323, kHeight = 221;
    CPU::Image    image(kWidth, kHeight), source(kWidth, kHeight);
    Canvas        cpu(image), gpu(kWidth, kHeight, host);
    std::mt19937  random(13240);
    int           trial = 0;
    for (double sigma : {2.0, 3.25, 4.0, 11.0, 12.0, 24.0, 27.0, 28.0, 42.0}) {
        /*
         * Touch both edges, translate into the interior, then change one
         * interior pixel without moving any of the four nonzero bounds.
         */
        for (int mode = 0; mode < 12; ++mode) {
            Canvas paintSource(source);
            paintSource.Clear();
            const int x = mode == 0 ? 0 : mode == 1 ? 209 : 49;
            const int y = mode == 0 ? 0 : mode == 1 ? 138 : 63;
            Paint     fill;
            fill.SetColor(0xb357361c);
            paintSource.DrawRect(x, y, 114, 83, fill);
            if (mode == 3) {
                source.Row(y + 50)[x + 20] = 0xff1030f0;
            }
            if (mode == 5 || mode == 6 || mode == 7 || mode == 8) {
                for (auto& pixel : source.Pixels()) {
                    const auto color = 0xff000000u | random();
                    pixel            = CPU::Detail::ScalePixel(color, random() & 255);
                }
            } else if (mode == 11) {
                paintSource.Clear();
            }
            /*
             * Fractional shadows must preserve tint-before-interpolation.
             * Single-axis, clamped and large-radius filters cover both shaders.
             */
            CPU::ImageEffects effects;
            if (mode == 4 || mode == 7 || mode == 8 || mode == 9 || mode == 10) {
                const CPU::Point offset = mode == 10 ? CPU::Point{.5, -2.75}
                                          : mode & 1 ? CPU::Point{-13, 7}
                                                     : CPU::Point{5, -17};
                effects.Add(CPU::DropShadow(offset, sigma, 0x913f257c));
            } else if (mode == 5 || mode == 6) {
                effects.Add(CPU::GaussianBlur(
                    mode == 5 ? sigma : 0,
                    mode == 6 ? sigma : 0,
                    CPU::BlurQuality::FAST,
                    CPU::BlurEdge::CLAMP));
            } else {
                effects.Add(CPU::GaussianBlur(sigma));
            }
            if (mode % 3) {
                effects.Add(CPU::ColorFilter::Contrast(1.25));
            }
            /*
             * Materialize the reference separately. Opacity and placement
             * change after filtering and must never enter the retained pixels.
             */
            Paint paint;
            paint.SetOpacity(static_cast<std::uint8_t>(255 - 7 * mode));
            const CPU::Point origin{double(mode % 7 - 3), double(4 - mode % 9)};
            cpu.Clear(0x9525518a);
            gpu.Clear(0x9525518a);
            cpu.DrawImage(*effects.Apply(source), origin, paint);
            paint.SetImageEffects(&effects);
            gpu.DrawImage(source, origin, paint);
            CheckEffectFrame(image, gpu, 1000 + trial++, 0);
        }
    }
    std::printf("image_effects=%d cpu_gpu_pixels=%d peak=0\n", trial, trial * kWidth * kHeight);
}

/**
 * @brief Exercise isolated filters, backdrop halos, nested groups and every blend operator.
 * @param host Borrowed device or externally initialized graphics context.
 * @throws std::runtime_error On incorrect restoration, filter output or blend order.
 */
void CheckEffects(const HostContext& host) {
    /*
     * Odd extents cross both axes of a compute tile. Random valid premultiplied
     * inputs expose channel order, half-byte rounding and stale scratch data.
     */
    constexpr int kWidth = 263, kHeight = 137;
    CPU::Image    image(kWidth, kHeight), source(kWidth, kHeight);
    Canvas        cpu(image), gpu(kWidth, kHeight, host);
    std::mt19937  random(3169);
    for (auto& pixel : source.Pixels()) {
        const auto color = 0xff000000u | random();
        pixel            = CPU::Detail::ScalePixel(color, random() & 255);
    }
    const CPU::ColorFilter filters[] = {
        CPU::ColorFilter::Grayscale(),
        CPU::ColorFilter::Invert(),
        CPU::ColorFilter::Saturation(0.75),
        CPU::ColorFilter::Saturation(16),
        CPU::ColorFilter::Saturation(1),
        CPU::ColorFilter::Saturation(1.2),
        CPU::ColorFilter({0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0.5, 0.1})};
    const auto   shadow      = CPU::DropShadow({-2.25, 4.5}, 3, 0x80402010).Apply(source);
    const double sigmas[][2] = {
        {   0,    0},
        {   0,    4},
        {   6,    0},
        {   2,    2},
        {3.25,  7.5},
        {21.5, 21.5},
        {  22,   22},
        {  43,   43},
        {  44,    3},
        {0.75,  1.5},
        {   4,    3},
        {   8,    4}
    };
    unsigned peak  = 0;
    int      trial = 0;
    for (const auto& sigma : sigmas) {
        for (auto edge : {CPU::BlurEdge::TRANSPARENT, CPU::BlurEdge::CLAMP}) {
            /*
             * The final entry deliberately requires the exact kernel. Zero,
             * oversized and hybrid axes exercise independent filter decisions.
             */
            const auto quality = sigma[0] == 8 ? CPU::BlurQuality::EXACT : CPU::BlurQuality::FAST;
            const CPU::GaussianBlur blur(sigma[0], sigma[1], quality, edge);
            for (int mode = 0; mode < 8; ++mode) {
                Paint group;
                if (mode != 1) {
                    group.SetContentBlur(&blur);
                }
                if (mode > 0 && mode < 6) {
                    group.SetBackgroundBlur(&blur);
                }
                if (mode >= 2) {
                    group.SetLayerColorFilter(&filters[(trial / 8 + mode) % std::size(filters)]);
                    group.SetOpacity(mode == 7 ? 255 : 157);
                }
                group.SetAntialias(mode != 4);

                /*
                 * Cover clear-only backgrounds, outside-crop contributions,
                 * both clip modes, a one-pixel tile and nested layers.
                 */
                for (auto* canvas : {&cpu, &gpu}) {
                    canvas->Clear(mode == 1 ? 0x80402010 : 0);
                    if (mode > 1 && mode < 6) {
                        canvas->DrawImage(source);
                    }
                    if (mode == 0 || mode == 1 || mode == 7) {
                        canvas->SaveLayer(group);
                    } else if (mode == 3 || mode == 4) {
                        canvas->SaveLayer({3.25, 4.75, 211.25, 112.75}, group);
                    } else if (mode == 5) {
                        canvas->SaveLayer({262, 136, 1, 1}, group);
                    } else {
                        canvas->SaveLayer({23, 0, 191, 89}, group);
                    }
                    if (mode == 6) {
                        canvas->SaveLayer();
                    }
                    if (mode != 1) {
                        canvas->DrawImage(mode == 6 ? *shadow : source);
                    }
                    if (mode == 6) {
                        Check(canvas->Restore(), "Nested shadow layer");
                    }
                    Check(canvas->Restore(), "Filter layer");
                    canvas->Flush();
                }
                peak = std::max(
                    peak, CheckEffectFrame(image, gpu, trial++, mode >= 2 && mode < 7 ? 1 : 0));
            }
        }
    }

    /*
     * Compare each native layer operator and a subsequent independent draw.
     */
    for (int index = 0; index <= int(CPU::BlendOperator::HSL_LUMINOSITY); ++index) {
        Paint group;
        group.SetOperator(static_cast<CPU::BlendOperator>(index));
        group.SetOpacity(139);
        for (auto* canvas : {&cpu, &gpu}) {
            canvas->Clear(0xc0587821);
            canvas->SaveLayer({2, 7, 251, 93}, group);
            canvas->DrawImage(source);
            Check(canvas->Restore(), "Blend mode restore");
            canvas->Flush();
            canvas->DrawRect(31, 24, 17, 13);
        }
        peak = std::max(peak, CheckEffectFrame(image, gpu, trial++, 1));
    }
    /*
     * Each channel can select any other channel, including a repeated one.
     * Construct the expected words independently of either filtering kernel.
     */
    for (unsigned mapping = 0; mapping < 27; ++mapping) {
        std::array<double, 20> matrix{};
        const unsigned         red = mapping / 9, green = mapping / 3 % 3, blue = mapping % 3;
        matrix[red] = matrix[5 + green] = matrix[10 + blue] = matrix[18] = 1;
        const CPU::ColorFilter filter(matrix);
        Paint                  group;
        group.SetLayerColorFilter(&filter);
        for (auto* canvas : {&cpu, &gpu}) {
            canvas->Clear();
            canvas->SaveLayer(group);
            canvas->DrawImage(source);
            Check(canvas->Restore(), "Channel remap restore");
        }
        for (int y = 0; y < kHeight; ++y) {
            const auto input  = source.Row(y);
            const auto output = image.Row(y);
            for (int x = 0; x < kWidth; ++x) {
                const auto     pixel = input[x];
                const unsigned channels[]{(pixel >> 16) & 255, (pixel >> 8) & 255, pixel & 255};
                const auto     expected = (pixel & 0xff000000) | (channels[red] << 16) |
                                      (channels[green] << 8) | channels[blue];
                Check(output[x] == expected, "CPU matrix channel selection");
            }
        }
        peak = std::max(peak, CheckEffectFrame(image, gpu, trial++, 0));
    }

    /*
     * Queue enough alternating crops to wrap every upload slot repeatedly.
     * Polling the parent while the foreground is open also exercises a pending
     * clear advancing the ring between mapping and restoration.
     */
    const CPU::GaussianBlur wide(43, 0, CPU::BlurQuality::FAST, CPU::BlurEdge::CLAMP);
    const CPU::GaussianBlur vertical(0, 4);
    for (int index = 0; index < 36; ++index) {
        Paint group;
        group.SetContentBlur(index % 2 ? &wide : &vertical);
        if (index % 3 == 0) {
            group.SetBackgroundBlur(&vertical);
        }
        for (auto* canvas : {&cpu, &gpu}) {
            if (index % 6 == 0) {
                canvas->Clear(0xffffffff);
            }
            canvas->SaveLayer(
                {0, 0, double(kWidth - index % 5), double(kHeight - index % 7)}, group);
            if (index % 6 == 0) {
                Check(canvas->Readback()->Row(0)[0] == 0xffffffff, "Open group parent read");
            }
            Paint fill;
            fill.SetColor(index % 2 ? 0xffffffff : 0xff102030);
            canvas->DrawRect(0, index, kWidth, 28, fill);
            Check(canvas->Restore(), "Upload reuse restore");
        }
        if (index % 6 == 5) {
            peak = std::max(peak, CheckEffectFrame(image, gpu, trial++, 1));
        }
    }

    /*
     * A failed caller may abandon a mapped layer. Destroying it must release
     * all retained objects without submitting or reusing the open upload.
     */
    {
        Canvas abandoned(129, 9, host);
        Paint  group;
        group.SetContentBlur(&wide);
        abandoned.SaveLayer(group);
        abandoned.DrawRect(0, 0, 129, 9);
    }
    std::printf("effects=%d cpu_gpu_pixels=%d peak=%u\n", trial, trial * kWidth * kHeight, peak);
}

/**
 * @brief Validate ordered device effects before placement, clipping and mask tinting.
 * @param host Borrowed host device or automatic queue selection.
 * @throws std::runtime_error If an intermediate stage is lost, reused early or applied out of
 * order.
 */
void CheckFilterChains(const HostContext& host) {
    constexpr int kWidth = 93, kHeight = 71;
    CPU::Image    reference(kWidth, kHeight), source(37, 23), tile(7, 5);
    Canvas        cpu(reference), gpu(kWidth, kHeight, host);
    std::mt19937  random(8733);
    for (auto* bitmap : {&source, &tile}) {
        for (auto& pixel : bitmap->Pixels()) {
            const unsigned rgb = random() | 0xff000000u;
            pixel              = CPU::Detail::ScalePixel(rgb, random() & 255u);
        }
    }
    constexpr CPU::ColorStop kStops[] = {
        {0, 0xff1352b6},
        {1, 0xff982671}
    };
    unsigned peak  = 0;
    int      trial = 0;
    /*
     * Odd and even lengths alternate the last input attachment. Keep a
     * nontrivial stride, nonzero placement and partial alpha at every stage.
     */
    for (int count = 1; count <= 8; ++count) {
        CPU::ImageEffects steps;
        steps.Add(CPU::ColorFilter::Invert());
        if (count >= 2) {
            steps.Add(CPU::GaussianBlur(3.25));
        }
        if (count >= 3) {
            steps.Add(CPU::DropShadow({-1.5, 2.25}, 2, 0xb0316f20));
        }
        if (count >= 4) {
            steps.Add(CPU::ColorFilter::Contrast(1.25));
        }
        if (count >= 5) {
            steps.Add(CPU::GaussianBlur(0, 1.75, CPU::BlurQuality::EXACT, CPU::BlurEdge::CLAMP));
        }
        if (count >= 6) {
            steps.Add(CPU::ColorFilter::Grayscale());
        }
        if (count >= 7) {
            steps.Add(CPU::DropShadow({2.5, -1.25}, 0, 0xab6a5013));
        }
        if (count >= 8) {
            steps.Add(CPU::DropShadow({-4, 3}, 0, 0x76232451));
        }
        const auto filtered = steps.Apply(source);
        for (int mode = 0; mode < 4; ++mode) {
            Paint ink;
            if (mode == 1) {
                ink.SetColor(213, 134, 17, 183);
            }
            if (mode == 2) {
                ink.SetGradient(
                    CPU::Gradient::Linear({0, 0}, {32, 16}, kStops, CPU::GradientExtend::REFLECT));
            }
            if (mode == 3) {
                ink.SetImagePattern(tile, CPU::ImageExtend::REPEAT);
            }
            ink.SetOpacity(171);
            for (bool transformed : {false, true}) {
                for (auto* canvas : {&cpu, &gpu}) {
                    canvas->Clear(0xac532412);
                    if (transformed) {
                        canvas->SetTransform({2, 0, 0, 2, 5, 3});
                    }
                    ink.SetImageEffects(canvas == &gpu ? &steps : nullptr);
                    const auto& bitmap = canvas == &gpu ? source : *filtered;
                    if (mode) {
                        canvas->DrawMask(bitmap, {2, 4}, ink);
                    } else {
                        canvas->DrawImage(bitmap, {2, 4}, ink);
                    }
                    canvas->ResetTransform();
                }
                peak = std::max(peak, CheckEffectFrame(reference, gpu, 14000 + trial++, 1));
            }
        }
    }
    std::printf("filter_chains=%d peak=%u\n", trial, peak);
}

/**
 * @brief Exercise analytic gradients, repeated texels and independent mask tints.
 * @param host Native queue or current context used for all sampled draws.
 * @throws std::runtime_error If a byte differs by more than the sampling tolerance.
 */
void CheckTransformedPaint(const HostContext& host) {
    constexpr int kWidth = 73, kHeight = 49;
    CPU::Image    reference(kWidth, kHeight), tile(11, 7), mask(37, 23);
    Canvas        cpu(reference), gpu(kWidth, kHeight, host);
    std::mt19937  random(7629);
    for (auto* image : {&tile, &mask}) {
        for (auto& pixel : image->Pixels()) {
            const unsigned rgb = random() | 0xff000000u;
            pixel              = CPU::Detail::ScalePixel(rgb, random() & 255u);
        }
    }

    /*
     * Repeated positions exercise upper-bound sampling. The first and
     * last stops also differ to expose incorrect wrapping at a seam.
     */
    constexpr CPU::ColorStop kStops[] = {
        {     0, 0x80452e13},
        { 0.375, 0xff3120bc},
        { 0.375, 0xaa173565},
        {0.8125, 0x90225523},
        {     1, 0xffceb731}
    };
    const CPU::Affine transform{1, 0.125, 0, 1, -4.25, 3.125};
    int               trial = 0;
    unsigned          peak  = 0;
    /**
     * @brief Compare unmasked paint with the same brush sampled through alpha.
     * @param paint Prepared gradient or bitmap pattern.
     */
    const auto compare = [&](Paint& paint) {
        for (bool masked : {false, true}) {
            paint.SetOperator(
                masked ? CPU::BlendOperator::SOURCE_OVER : CPU::BlendOperator::SOURCE);
            paint.SetOpacity(masked ? 171 : 255);
            for (auto* canvas : {&cpu, &gpu}) {
                canvas->Clear(0x84331a13);
                if (masked) {
                    canvas->SetTransform({1.5, 0, 0, 1.25, 3.5, 4.25});
                    canvas->DrawMask(mask, {1, 2}, paint);
                    canvas->ResetTransform();
                } else {
                    canvas->DrawPaint(paint);
                }
            }
            peak = std::max(peak, CheckEffectFrame(reference, gpu, 13000 + trial++, 1));
        }
    };
    for (auto mode :
         {CPU::GradientInterpolation::PREMULTIPLIED, CPU::GradientInterpolation::STRAIGHT_SRGB}) {
        for (auto edge :
             {CPU::GradientExtend::NONE,
              CPU::GradientExtend::PAD,
              CPU::GradientExtend::REPEAT,
              CPU::GradientExtend::REFLECT}) {
            Paint ink;
            auto  linear = CPU::Gradient::Linear({0.25, 2.75}, {32.25, 19.75}, kStops, edge, mode);
            linear.SetUserTransform(transform);
            ink.SetGradient(linear);
            compare(ink);
            ink.SetGradient(
                CPU::Gradient::Radial({7.25, 18.25}, 1, {12.25, 21.25}, 18, kStops, edge, mode));
            compare(ink);
        }
    }
    Paint angular;
    angular.SetGradient(CPU::Gradient::Conic({31.5, 24.5}, 0.3125, kStops));
    compare(angular);
    for (auto filter : {CPU::ImageFilter::NEAREST, CPU::ImageFilter::BILINEAR}) {
        Paint ink;
        ink.SetImageFilter(filter);
        for (auto edge :
             {CPU::ImageExtend::NONE,
              CPU::ImageExtend::PAD,
              CPU::ImageExtend::REPEAT,
              CPU::ImageExtend::REFLECT}) {
            ink.SetImagePattern(tile, edge, transform);
            compare(ink);
        }
        /*
         * Use a reflected placement and a shear to ensure the source extent
         * never acts as a scissor on the transformed destination.
         */
        for (const CPU::Affine& placement : {
                 CPU::Affine{-2, 0,    0,   2, 49, 6},
                 CPU::Affine{ 2, 0, 0.25, 1.5, 13, 9}
        }) {
            for (auto* canvas : {&cpu, &gpu}) {
                canvas->Clear(0x84331a13);
                canvas->SetTransform(placement);
                canvas->DrawImage(tile, {0, 0}, ink);
                canvas->ResetTransform();
            }
            peak = std::max(peak, CheckEffectFrame(reference, gpu, 13000 + trial++, 1));
        }
    }
    std::printf("transformed_paints=%d peak=%u\n", trial, peak);
}

/**
 * @brief Compare sampled mesh sources and ordered mixed rendering across a flush.
 * @param host Host API and optional external context.
 * @throws std::runtime_error On unexpected coverage or lost attachment contents.
 */
void CheckSources(const HostContext& host) {
    CPU::Image image(67, 53), sprite(9, 7);
    Canvas     cpu(image), gpu(67, 53, host);
    for (int y = 0; y < 7; ++y) {
        for (int x = 0; x < 9; ++x) {
            sprite.Row(y)[x] = ((x + y) % 2) ? 0xff112233u : 0x80800000u;
        }
    }
    const CPU::ColorStop stops[] = {
        {0, 0xff002244},
        {1, 0xff88ccff}
    };
    for (auto* canvas : {&cpu, &gpu}) {
        canvas->Clear();
        Paint paint;
        paint.SetAntialias(false);
        paint.SetGradient(CPU::Gradient::Linear({0, 0}, {32, 0}, stops));
        canvas->DrawRect(3, 2, 32, 10, paint);
        paint.SetImagePattern(sprite);
        canvas->DrawRect(39, 2, 24, 11, paint);
        canvas->DrawImage(sprite, {-2, 18});
        canvas->SetTransform({.xx_ = 2, .yy_ = 2});
        canvas->DrawImage(sprite, {7, 9}, paint);
        canvas->ResetTransform();
        paint.SetColor(0xff00ff00);
        canvas->DrawMask(sprite, {38, 18}, paint);
        canvas->SaveLayer({1, 36, 52, 14});
        canvas->DrawImage(sprite, {4, 37});
        canvas->SaveLayer();
        canvas->DrawRect(21, 39, 4, 4, paint);
        Check(canvas->Restore() && canvas->Restore(), "Nested layer restore");
        paint.SetOperator(CPU::BlendOperator::XOR);
        canvas->DrawRect(54, 18, 3, 6, paint);
        canvas->Flush();
        paint.SetOperator(CPU::BlendOperator::SOURCE_OVER);
        canvas->DrawRect(60, 29, 3, 4, paint);
    }
    const auto result = gpu.Readback();
    int        peak   = 0;
    for (int y = 0; y < 53; ++y) {
        for (int x = 0; x < 67; ++x) {
            for (int shift = 0; shift < 32; shift += 8) {
                peak = std::max(
                    peak,
                    std::abs(
                        int((image.Row(y)[x] >> shift) & 255) -
                        int((result->Row(y)[x] >> shift) & 255)));
            }
        }
    }
    std::printf("sampled_sources_peak=%d\n", peak);
    Check(peak <= 1, "Sampled source or mixed submission mismatch");
}

/**
 * @brief Verify that unsupported device operations cannot invoke software compositing.
 * @param host Device provider for the isolated test canvas.
 * @throws std::runtime_error When a failed operation damages content or changes the backend.
 */
void CheckIsolation(const HostContext& host) {
    /*
     * The same paint is legal on a CPU canvas. Reject it on an unsupported
     * device before the save stack, current target or pending strips change.
     */
    CPU::Image image(51, 39);
    Canvas     cpu(image), gpu(51, 39, host);
    const auto backend = gpu.GetBackend();
    Check(!cpu.GetBackend() && backend.has_value(), "Independent target selection");
    Check(
        *backend != Backend::AUTOMATIC &&
            (host.backend_ == Backend::AUTOMATIC || host.backend_ == *backend),
        "Requested backend changed during initialization");
    /*
     * The default GPU must never handle an invalid explicit selection.
     * Try a value outside every public enum case on every host build.
     */
    bool invalidRejected = false;
    try {
        Canvas invalid(5, 3, static_cast<Backend>(127));
    } catch (const UnsupportedOperation&) {
        invalidRejected = true;
    }
    Check(invalidRejected, "Unknown backend must fail before opening a device");
    gpu.SaveLayer(Paint{});
    Check(gpu.GetBackend() == backend, "Child backend changed");
    gpu.SaveLayer(Paint{});
    Check(gpu.GetBackend() == backend, "Nested child backend changed");
    Check(gpu.Restore() && gpu.Restore() && gpu.GetBackend() == backend, "Restore changed backend");
    Paint                   group, ink;
    const CPU::GaussianBlur unsupported(100);
    group.SetContentBlur(&unsupported);
    ink.SetColor(0xffbf7432);
    cpu.Clear(0xff203040);
    cpu.SaveLayer(group);
    cpu.DrawRect(3, 1, 7, 6, ink);
    Check(cpu.Restore(), "CPU layer unavailable");
    gpu.Clear(0xff203040);
    gpu.DrawRect(3, 1, 7, 6, ink);
    bool rejected = false;
    try {
        gpu.SaveLayer(group);
    } catch (const UnsupportedOperation&) {
        rejected = true;
    }
    Check(rejected && !gpu.Restore(), "Hardware-only save changed the stack");
    Check(!cpu.GetBackend() && gpu.GetBackend() == backend, "Failed draw changed backend");
    gpu.DrawRect(43, 35, 2, 2, ink);
    const auto result = gpu.Readback();
    Check(
        gpu.GetBackend() == backend && result->Row(1)[3] == 0xffbf7432 &&
            result->Row(35)[43] == 0xffbf7432 && result->Row(23)[33] == 0xff203040,
        "Rejected group damaged pending GPU work");
    std::puts("backend_isolation=passed");
}

/**
 * @brief Exercise translated, mutated and edge-clipped private layers across cache reuse.
 * @param host Device provider for the tested framebuffer.
 * @throws std::runtime_error When a filtered layer differs from the reference.
 */
void CheckLayerMotion(const HostContext& host) {
    Canvas     gpu(351, 241, host);
    CPU::Image image(351, 241);
    Canvas     cpu(image);
    Paint      layer, ink;
    /*
     * Hold the bounding box fixed across color and interior changes. Alternate
     * kernels with the same support, then move the halo outside the attachment.
     */
    for (int frame = 0; frame < 14; ++frame) {
        const CPU::GaussianBlur blur(frame < 5 ? 4 : frame < 8 ? 1.25 : frame < 11 ? 1.3 : 3.25);
        layer.SetContentBlur(&blur);
        const int x = frame == 12 ? 1 : frame == 13 ? 262 : 32 + 3 * frame;
        for (auto* canvas : {&cpu, &gpu}) {
            canvas->Clear(0x80402118);
            canvas->SaveLayer(layer);
            ink.SetColor(0xff226eb7);
            canvas->DrawRect(x, 55 + frame, 88, 72, ink);
            ink.SetColor(frame == 3 ? 0xff802010 : 0x80302010);
            canvas->DrawRect(x + 22, 62 + frame, frame == 4 ? 25 : 26, 17, ink);
            Check(canvas->Restore(), "Motion layer restore");
        }
        CheckEffectFrame(image, gpu, 2000 + frame, 0);
    }
    std::printf("layer_motion=14 peak=0\n");
}

/**
 * @brief Move filtered content across each crop edge and vary the restore operator.
 * @param host Device provider for the private attachment and its parent.
 * @throws std::runtime_error If an exposed halo or transparent source differs from CPU output.
 */
void CheckLayerHalo(const HostContext& host) {
    constexpr int kWidth = 389, kHeight = 279;
    Canvas        gpu(kWidth, kHeight, host);
    CPU::Image    image(kWidth, kHeight);
    Canvas        cpu(image);
    Paint         group, ink;
    unsigned      trial = 0;
    /*
     * The first pair leaves enough room for the entire kernel. Subsequent
     * positions expose previously clipped samples on all four sides.
     */
    constexpr int kOrigins[][2] = {
        {100,  93},
        {142, 111},
        {  0,   0},
        {272,   0},
        {272, 182},
        {  0, 182},
        {100,  93}
    };
    for (const auto& blur :
         {CPU::GaussianBlur(4),
          CPU::GaussianBlur(24),
          CPU::GaussianBlur(12, 0),
          CPU::GaussianBlur(0, 12),
          CPU::GaussianBlur(1.25, CPU::BlurQuality::EXACT)}) {
        group.SetContentBlur(&blur);
        for (const auto op :
             {CPU::BlendOperator::SOURCE,
              CPU::BlendOperator::SOURCE_OVER,
              CPU::BlendOperator::DESTINATION_IN}) {
            group.SetOperator(op);
            for (const auto& [x, y] : kOrigins) {
                for (auto* canvas : {&cpu, &gpu}) {
                    canvas->Clear(0xff183777);
                    canvas->SaveLayer({13, 9, 357, 245}, group);
                    ink.SetColor(0xff3381bc);
                    canvas->DrawRect(13 + x, 9 + y, 85, 63, ink);
                    ink.SetColor(0x80452205);
                    canvas->DrawRect(27 + x, 16 + y, 45, 24, ink);
                    Check(canvas->Restore(), "Restore translated halo");
                }
                CheckEffectFrame(image, gpu, 3000 + trial, 0);
                ++trial;
            }
        }
    }
    /*
     * A color matrix may make a transparent sample visible. Keep the same
     * unfiltered key while alternating opacity, operator and mask bias.
     */
    const CPU::GaussianBlur blur(3.25);
    const CPU::ColorFilter  bias(
        {1, 0, 0, 0, 0.25, 0, 1, 0, 0, 0.125, 0, 0, 1, 0, 0, 0, 0, 0, 0.5, 0.25});
    group.SetContentBlur(&blur);
    for (int index = 0; index <= int(CPU::BlendOperator::HSL_LUMINOSITY); ++index) {
        group.SetOperator(static_cast<CPU::BlendOperator>(index));
        for (const bool adjust : {false, true}) {
            group.SetLayerColorFilter(adjust ? &bias : nullptr);
            group.SetOpacity(adjust ? 151 : 255);
            for (auto* canvas : {&cpu, &gpu}) {
                canvas->Clear(0xc0587821);
                canvas->SaveLayer({13, 9, 357, 245}, group);
                ink.SetColor(0x80452205);
                canvas->DrawRect(adjust ? 110 : 13, adjust ? 125 : 9, 67, 53, ink);
                Check(canvas->Restore(), "Restore color-adjusted halo");
            }
            CheckEffectFrame(image, gpu, 3000 + trial, 0);
            ++trial;
        }
    }
    std::printf("layer_halo=%u peak=0\n", trial);
}

/**
 * @brief Check direct and box kernels, simultaneous filters and integral shadows.
 * @param host Borrowed or automatic device context.
 * @throws std::runtime_error On a stale intermediate, incorrect edge or changed channel.
 */
void CheckSharedFilters(const HostContext& host) {
    constexpr int kWidth = 83, kHeight = 57;
    CPU::Image    image(kWidth, kHeight), sprite(41, 29);
    Canvas        cpu(image), gpu(kWidth, kHeight, host);
    std::mt19937  random(391);
    int           trial = 0;
    for (auto edge : {CPU::BlurEdge::TRANSPARENT, CPU::BlurEdge::CLAMP}) {
        for (const auto& blur :
             {CPU::GaussianBlur(0, 5, CPU::BlurQuality::FAST, edge),
              CPU::GaussianBlur(4, 0, CPU::BlurQuality::FAST, edge),
              CPU::GaussianBlur(3.25, 2.75, CPU::BlurQuality::EXACT, edge),
              CPU::GaussianBlur(1.25, 6, CPU::BlurQuality::FAST, edge),
              CPU::GaussianBlur(12, 5, CPU::BlurQuality::FAST, edge)}) {
            for (int mode = 0; mode < 6; ++mode) {
                for (auto& pixel : sprite.Pixels()) {
                    const unsigned color = 0xff000000u | random();
                    pixel                = CPU::Detail::ScalePixel(color, random() & 255);
                }
                const auto invert = CPU::ColorFilter::Invert();
                Paint      group, ink;
                group.SetOpacity(175);
                group.SetLayerColorFilter(&invert);
                group.SetContentBlur(mode == 1 ? nullptr : &blur);
                group.SetBackgroundBlur(mode == 0 ? nullptr : &blur);
                if (mode == 3) {
                    group.SetOperator(CPU::BlendOperator::DESTINATION_ATOP);
                }
                if (mode >= 4) {
                    CPU::ImageEffects chain;
                    if (mode == 4) {
                        chain.Add(blur);
                    } else {
                        chain.Add(CPU::DropShadow({-3, 4}, 3.25, 0xb3624312));
                    }
                    chain.Add(invert);
                    ink.SetImageEffects(&chain);
                    ink.SetOpacity(155);
                }
                for (auto* canvas : {&cpu, &gpu}) {
                    canvas->Clear(0x9a422318);
                    canvas->DrawImage(sprite, {1, 7});
                    if (mode < 4) {
                        canvas->SaveLayer({2, 0, 73, 49}, group);
                    }
                    canvas->DrawImage(sprite, {18, 11}, ink);
                    if (mode < 4) {
                        Check(canvas->Restore(), "Restore filtered group");
                    }
                }
                CheckEffectFrame(image, gpu, 10000 + trial++, 0);
            }
        }
    }
    std::printf("shared_filters=%d peak=0\n", trial);
}

/**
 * @brief Exercise the shared integer layer operators on mixed-alpha pixels.
 * @param host Device provider for the target and its nested layers.
 * @throws std::runtime_error When an operator or coverage stage changes any byte.
 */
void CheckLayerOperators(const HostContext& host) {
    constexpr int kWidth = 79, kHeight = 61;
    CPU::Image    image(kWidth, kHeight), front(kWidth, kHeight), back(kWidth, kHeight);
    Canvas        cpu(image), gpu(kWidth, kHeight, host);
    std::mt19937  random(223);
    for (auto* plane : {&front, &back}) {
        for (auto& pixel : plane->Pixels()) {
            const unsigned color = random() | 0xff000000u;
            pixel                = CPU::Detail::ScalePixel(color, random() & 255);
        }
    }
    const CPU::GaussianBlur identity(0);
    Paint                   group;
    int                     trial = 0;
    unsigned                peak  = 0;
    for (int op = 0; op <= int(CPU::BlendOperator::HSL_LUMINOSITY); ++op) {
        group.SetOperator(static_cast<CPU::BlendOperator>(op));
        for (bool backdrop : {false, true}) {
            group.SetBackgroundBlur(backdrop ? &identity : nullptr);
            for (auto opacity : {1, 91, 173, 255}) {
                group.SetOpacity(static_cast<std::uint8_t>(opacity));
                for (auto* canvas : {&cpu, &gpu}) {
                    canvas->Clear();
                    canvas->DrawImage(back);
                    canvas->SaveLayer({1.25, 3.5, 75.5, 54.25}, group);
                    canvas->DrawImage(front, {5, 7});
                    Check(canvas->Restore(), "Restore integer operator");
                }
                peak = std::max(
                    peak,
                    CheckEffectFrame(
                        image,
                        gpu,
                        8000 + trial++,
                        op <= int(CPU::BlendOperator::MULTIPLY) ? 0 : 1));
            }
        }
    }
    std::printf("layer_operators=%d peak=%u\n", trial, peak);
    /*
     * A mask applies its source alpha before blending. A geometric clip
     * interpolates the completed result, including transparent samples.
     */
    trial = 0;
    peak  = 0;
    CPU::Path clip;
    clip.AddRectangle({7.25, 3.5}, 61.5, 40.25);
    Paint ink;
    ink.SetColor(209, 89, 122, 142);
    for (int op = 0; op <= int(CPU::BlendOperator::HSL_LUMINOSITY); ++op) {
        ink.SetOperator(static_cast<CPU::BlendOperator>(op));
        for (bool mask : {false, true}) {
            for (bool clipped : {false, true}) {
                for (auto opacity : {91, 255}) {
                    ink.SetOpacity(static_cast<std::uint8_t>(opacity));
                    for (auto* canvas : {&cpu, &gpu}) {
                        canvas->Clear();
                        canvas->DrawImage(back);
                        if (clipped) {
                            canvas->Clip(clip);
                        }
                        if (mask) {
                            canvas->DrawMask(front, {-4, 3}, ink);
                        } else {
                            canvas->DrawImage(front, {-4, 3}, ink);
                        }
                        canvas->ResetClip();
                    }
                    peak = std::max(
                        peak,
                        CheckEffectFrame(
                            image,
                            gpu,
                            9000 + trial++,
                            op <= int(CPU::BlendOperator::MULTIPLY) ? 0 : 1));
                }
            }
        }
    }
    std::printf("sample_operators=%d peak=%u\n", trial, peak);
    /*
     * Paths combine their coverage with opacity, while a whole-surface paint
     * can use a separate clip after the operator. Exercise both orderings.
     */
    trial = 0;
    peak  = 0;
    CPU::Path outline;
    outline.AddRectangle({2, 3}, 57, 35);
    for (int op = 0; op <= int(CPU::BlendOperator::HSL_LUMINOSITY); ++op) {
        ink.SetOperator(static_cast<CPU::BlendOperator>(op));
        for (bool fill : {false, true}) {
            for (bool clipped : {false, true}) {
                for (auto opacity : {91, 255}) {
                    ink.SetOpacity(static_cast<std::uint8_t>(opacity));
                    for (auto* canvas : {&cpu, &gpu}) {
                        canvas->Clear(0x97413823);
                        if (clipped) {
                            canvas->DrawImage(back);
                            canvas->Clip(clip);
                        }
                        if (fill) {
                            canvas->DrawPaint(ink);
                        } else {
                            canvas->Draw(outline, ink);
                        }
                        canvas->ResetClip();
                    }
                    peak = std::max(
                        peak,
                        CheckEffectFrame(
                            image,
                            gpu,
                            11000 + trial++,
                            op <= int(CPU::BlendOperator::MULTIPLY) ? 0 : 1));
                }
            }
        }
    }
    std::printf("solid_operators=%d peak=%u\n", trial, peak);
    for (auto* canvas : {&cpu, &gpu}) {
        canvas->Clear();
        canvas->DrawImage(back);
        canvas->Clip(clip);
        canvas->Clear(CPU::Region({4, 2, 29, 52}), 0x98341213);
        canvas->ResetClip();
    }
    CheckEffectFrame(image, gpu, 12000, 0);
    std::puts("clipped_damage=1 peak=0");
}

/**
 * @brief Require identical pointwise rendering on CPU and every graphics API.
 * @param host Selected adapter or external queue under test.
 * @throws std::runtime_error When a draw fails or a premultiplied channel changes.
 */
void CheckAlignedSources(const HostContext& host) {
    constexpr int          kWidth = 91, kHeight = 67;
    CPU::Image             image(kWidth, kHeight), sprite(43, 37);
    Canvas                 cpu(image), gpu(kWidth, kHeight, host);
    const CPU::ColorFilter filters[]{
        CPU::ColorFilter::Invert(),
        CPU::ColorFilter::Contrast(1.25),
        CPU::ColorFilter::Grayscale(),
        CPU::ColorFilter::Saturation(0.75)};
    const CPU::GaussianBlur identity(0);
    std::mt19937            random(312);
    CPU::Path               clip;
    clip.AddRectangle({2.25, 4.5}, 78.5, 53.75);
    int trial = 0;
    for (int frame = 0; frame < 16; ++frame) {
        for (auto& pixel : sprite.Pixels()) {
            const unsigned color = random() | 0xff000000u;
            pixel                = CPU::Detail::ScalePixel(color, random() & 255);
        }
        const auto& filter = filters[frame % std::size(filters)];
        for (int mode = 0; mode < 6; ++mode) {
            const CPU::Point origin{double((frame * 13) % 82 - 9), double((frame * 7) % 61 - 8)};
            Paint            ink;
            ink.SetColor(147, 37, 209, 175);
            ink.SetOpacity(static_cast<std::uint8_t>(255 - frame * 11));
            CPU::ImageEffects effects;
            if (mode == 2) {
                effects.Add(filter);
                ink.SetImageEffects(&effects);
            }
            Paint group;
            group.SetOpacity(173);
            group.SetLayerColorFilter(&filter);
            if (mode == 5) {
                group.SetBackgroundBlur(&identity);
            }
            for (auto* canvas : {&cpu, &gpu}) {
                canvas->Clear(0xbd1d462c);
                if (frame & 1) {
                    canvas->DrawRect(3, 4, 51, 32);
                }
                if (frame & 2) {
                    canvas->Clip(clip);
                }
                if (mode >= 3) {
                    canvas->SaveLayer({1, 2, double(81 - frame % 3), 59}, group);
                    if (mode == 4) {
                        canvas->SaveLayer({4, 7, 55, 33});
                    }
                }
                if (mode == 1 || mode == 4) {
                    canvas->DrawMask(sprite, origin, ink);
                } else {
                    canvas->DrawImage(sprite, origin, ink);
                }
                if (mode == 4) {
                    Check(canvas->Restore(), "Restore sampled inner layer");
                }
                if (mode >= 3) {
                    Check(canvas->Restore(), "Restore sampled outer layer");
                }
                canvas->ResetClip();
            }
            CheckEffectFrame(image, gpu, 7000 + trial++, 0);
        }
    }
    std::printf("aligned_sources=%d peak=0\n", trial);
}

/**
 * @brief Sweep the transition between both SIMD strip lengths and the portable scan.
 * @param host Provider of the private target and its serial submission queue.
 * @throws std::runtime_error If a window selection changes a premultiplied byte.
 */
void CheckBlurStrips(const HostContext& host) {
    constexpr int kWidth = 269, kHeight = 83;
    Canvas        gpu(kWidth, kHeight, host);
    CPU::Image    image(kWidth, kHeight), source(kWidth, kHeight);
    Canvas        cpu(image);
    std::mt19937  random(5051);
    for (auto& pixel : source.Pixels()) {
        const unsigned color = 0xff000000u | random();
        pixel                = CPU::Detail::ScalePixel(color, random() & 255);
    }
    Paint layer;
    layer.SetOperator(CPU::BlendOperator::SOURCE);
    int trial = 0;
    /*
     * Quarter-pixel increments cross the 32 and 80 pixel support limits
     * and exercise each odd window residue with nonconstant channel data.
     */
    for (int step = 8; step <= 112; ++step) {
        const double sigma = step * 0.25;
        for (auto edge : {CPU::BlurEdge::CLAMP, CPU::BlurEdge::TRANSPARENT}) {
            const CPU::GaussianBlur blur(
                step % 3 == 0 ? 0 : sigma, step % 3 == 1 ? 0 : sigma, CPU::BlurQuality::FAST, edge);
            layer.SetContentBlur(&blur);
            for (auto* canvas : {&cpu, &gpu}) {
                canvas->Clear(0xff1d362c);
                canvas->SaveLayer(layer);
                canvas->DrawImage(source);
                Check(canvas->Restore(), "Restore strip sweep");
            }
            CheckEffectFrame(image, gpu, 6000 + trial++, 0);
        }
    }
    std::printf("blur_strips=%d peak=0\n", trial);
}

/**
 * @brief Alternate empty, inline and submitted children over a changing parent.
 * @param host Borrowed device provider for the queue under test.
 * @throws std::runtime_error If a restore fails or any channel differs from the CPU.
 */
void CheckBackdropInputs(const HostContext& host) {
    constexpr int          kWidth = 149, kHeight = 97;
    Canvas                 gpu(kWidth, kHeight, host);
    CPU::Image             image(kWidth, kHeight);
    Canvas                 cpu(image);
    const CPU::ColorFilter bias(
        {1, 0, 0, 0, 0.25, 0, 1, 0, 0, 0.125, 0, 0, 1, 0, 0, 0, 0, 0, 0.5, 0.25});
    const CPU::GaussianBlur background(4, CPU::BlurQuality::FAST, CPU::BlurEdge::CLAMP);
    const CPU::GaussianBlur identity(0), horizontal(24, 0), vertical(0, 4);
    Paint                   layer, ink;
    int                     trial = 0;
    for (int index = 0; index <= int(CPU::BlendOperator::HSL_LUMINOSITY); ++index) {
        layer.SetOperator(static_cast<CPU::BlendOperator>(index));
        for (int mode = 0; mode < 6; ++mode) {
            /*
             * Keep identical attachment dimensions. Restores after an explicit
             * flush must sample that attachment even with no pending strips.
             */
            layer.SetBackgroundBlur(mode == 4 ? &identity : &background);
            layer.SetContentBlur(mode < 2 ? nullptr : mode < 4 ? &horizontal : &vertical);
            layer.SetLayerColorFilter(mode == 3 || mode == 4 ? &bias : nullptr);
            layer.SetOpacity(mode < 2 ? 255 : 153);
            for (auto* canvas : {&cpu, &gpu}) {
                canvas->Clear(0xc0587821);
                ink.SetColor(0xda2e6394);
                canvas->DrawRect(7 + trial % 41, 5, 65, 61, ink);
                canvas->SaveLayer({3, 0, 137, 89}, layer);
                if (mode == 0 || mode == 2 || mode == 5) {
                    ink.SetColor(0x92381269);
                    canvas->DrawRect(0, 9, 91, 47, ink);
                    if (mode == 2) {
                        canvas->Flush();
                    }
                }
                Check(canvas->Restore(), "Restore backdrop with alternating foreground");
            }
            CheckEffectFrame(image, gpu, 5000 + trial++, 0);
        }
    }
    std::printf("backdrop_inputs=%d peak=0\n", trial);
}

/**
 * @brief Check large empty layers whose backdrop extends outside a fractional clip.
 * @param host Device and queue providing the parent texture.
 * @throws std::runtime_error If restoring or reading the filtered parent changes any byte.
 */
void CheckBackdropCrops(const HostContext& host) {
    constexpr int kWidth = 359, kHeight = 293;
    CPU::Image    image(kWidth, kHeight), source(kWidth, kHeight);
    Canvas        cpu(image), gpu(kWidth, kHeight, host);
    std::mt19937  random(7319);
    for (auto& pixel : source.Pixels()) {
        const unsigned color = 0xff000000u | random();
        pixel                = CPU::Detail::ScalePixel(color, random() & 255);
    }
    Paint layer;
    int   trial = 0;
    for (const auto edge : {CPU::BlurEdge::CLAMP, CPU::BlurEdge::TRANSPARENT}) {
        for (const auto& blur :
             {CPU::GaussianBlur(2, 2.5, CPU::BlurQuality::FAST, edge),
              CPU::GaussianBlur(4, 3.25, CPU::BlurQuality::FAST, edge),
              CPU::GaussianBlur(4, 4, CPU::BlurQuality::FAST, edge)}) {
            layer.SetBackgroundBlur(&blur);
            /*
             * Keep the interior crop beyond the widest halo. The other
             * crop touches two physical edges, so it must extend those
             * samples according to the requested edge rule.
             */
            for (const bool inset : {false, true}) {
                CPU::Path clip;
                clip.AddRectangle(inset ? CPU::Point{23.25, 15.5} : CPU::Point{}, 301.5, 253.25);
                for (const auto opacity : {93, 255}) {
                    layer.SetOpacity(static_cast<std::uint8_t>(opacity));
                    for (auto* canvas : {&cpu, &gpu}) {
                        canvas->Clear();
                        canvas->DrawImage(source);
                        canvas->Clip(clip);
                        canvas->SaveLayer(layer);
                        Check(canvas->Restore(), "Restore clipped empty backdrop");
                        canvas->ResetClip();
                    }
                    CheckEffectFrame(image, gpu, 16000 + trial++, 0);
                }
            }
        }
    }
    std::printf("backdrop_crops=%d peak=0\n", trial);
}

/**
 * @brief Check reduced layer edges and direct color restores against independent CPU draws.
 * @param host Provider of the private attachment and parent target.
 * @throws std::runtime_error When any sample differs, including a partial reduction block.
 */
void CheckLayerSampling(const HostContext& host) {
    /*
     * Odd dimensions retain a partial block at each reduction level.
     * Opaque input may bypass isolation only in the unfiltered spatial case.
     */
    constexpr int kWidth = 301, kHeight = 227;
    CPU::Image    image(kWidth, kHeight);
    Canvas        cpu(image), gpu(kWidth, kHeight, host);
    Paint         group, ink;
    int           trial = 0;
    for (const auto& adjust :
         {CPU::ColorFilter::Grayscale(),
          CPU::ColorFilter::Invert(),
          CPU::ColorFilter::Contrast(1.25),
          CPU::ColorFilter::Saturation(0.75)}) {
        group.SetLayerColorFilter(&adjust);
        for (const int sigma : {0, 8, 12, 24, 43}) {
            for (const bool clamp : {false, true}) {
                const CPU::GaussianBlur blur(
                    sigma,
                    CPU::BlurQuality::FAST,
                    clamp ? CPU::BlurEdge::CLAMP : CPU::BlurEdge::TRANSPARENT);
                group.SetContentBlur(sigma ? &blur : nullptr);
                for (auto* canvas : {&cpu, &gpu}) {
                    canvas->Clear(0x9b243619);
                    canvas->SaveLayer(group);
                    ink.SetColor(0xff5b8063);
                    canvas->DrawRect(0, 0, 237, 127, ink);
                    ink.SetColor(clamp ? 0xb5732939 : 0xff49a935);
                    canvas->DrawRect(69, 17, 232, 210, ink);
                    ink.SetColor(0xff012aff);
                    canvas->DrawRect(300, 0, 1, 227, ink);
                    Check(canvas->Restore(), "Restore reduced or adjusted layer");
                }
                CheckEffectFrame(image, gpu, 16000 + trial++, 0);
            }
        }
    }
    std::printf("layer_sampling=%d peak=0\n", trial);
}

/**
 * @brief Exercise both active-mask words and the ordinary pass above the rectangle limit.
 * @param host Device providing the filtered layer and its parent.
 * @throws std::runtime_error If ordering, edge multiplicity or padding changes a byte.
 */
void CheckRectangleBlur(const HostContext& host) {
    /*
     * Odd dimensions leave partial strips on both axes. The tall crop fits
     * all 128 distinct rectangle edges with space for both transparent halos.
     */
    constexpr int kWidth = 287, kHeight = 521;
    Canvas        gpu(kWidth, kHeight, host);
    CPU::Image    image(kWidth, kHeight);
    Canvas        cpu(image);
    Paint         layer, ink;
    int           trial = 0;
    for (const auto& blur :
         {CPU::GaussianBlur(2, 2.5),
          CPU::GaussianBlur(3.25, 4),
          CPU::GaussianBlur(4, 4),
          CPU::GaussianBlur(24, 4),
          CPU::GaussianBlur(24, 24)}) {
        layer.SetContentBlur(&blur);
        for (int count : {1, 32, 33, 64, 65}) {
            /*
             * Alternate unique endpoints and coincident top/bottom events.
             * Semitransparent overlaps expose changes to painter order, even
             * when the last rectangle occupies the high bit of the mask.
             */
            for (const bool shared : {false, true}) {
                for (auto* canvas : {&cpu, &gpu}) {
                    canvas->Clear(0xb1374115);
                    canvas->SaveLayer(layer);
                    for (int i = 0; i < count; ++i) {
                        const int x = (i * 17) % 172;
                        const int y = shared ? (i % 8) * 64 : i * 7;
                        ink.SetColor(i % 2 ? 0x93661943 : 0xbb477521);
                        canvas->DrawRect(x, y, 115, shared ? 64 : 31, ink);
                    }
                    Check(canvas->Restore(), "Restore overlapping rectangle blur");
                }
                CheckEffectFrame(image, gpu, 15000 + trial++, 0);
            }
        }
    }
    std::printf("rectangle_blur=%d peak=0\n", trial);
}

/**
 * @brief Reuse private planes across overlapping restores without synchronizing each draw.
 * @param host Device provider for the queue shared by the parent and its children.
 * @throws std::runtime_error If a queued reader observes a later layer's samples.
 */
void CheckQueuedLayers(const HostContext& host) {
    constexpr int           kWidth = 431, kHeight = 327;
    Canvas                  gpu(kWidth, kHeight, host);
    CPU::Image              image(kWidth, kHeight);
    Canvas                  cpu(image);
    const CPU::GaussianBlur narrow(4), wide(24);
    Paint                   layer, ink;
    /*
     * Each batch outlives the three upload slots. Keep previous draws visible
     * while changing the output size, convolution support and painter order.
     */
    constexpr int kBatches = 8, kRestores = 12;
    for (int batch = 0; batch < kBatches; ++batch) {
        for (auto* canvas : {&cpu, &gpu}) {
            canvas->Clear(0xb1374115);
            for (int i = 0; i < kRestores; ++i) {
                const int x = 9 + (i * 29 + batch * 17) % 287;
                const int y = 7 + (i * 53 + batch * 13) % 177;
                layer.SetContentBlur(i % 4 < 2 ? &wide : &narrow);
                layer.SetOpacity(static_cast<std::uint8_t>(121 + i * 9));
                canvas->SaveLayer({9, 7, 379, 281}, layer);
                for (int j = 0; j < 2; ++j) {
                    const int order = (i / 4 + j) % 2;
                    ink.SetColor(order ? 0xbc661943 : 0xe7977521);
                    canvas->DrawRect(x + order * 19, y + order * 23, 48 + batch * 3, 65, ink);
                }
                Check(canvas->Restore(), "Restore queued filtered layer");
            }
        }
        CheckEffectFrame(image, gpu, 4000 + batch, 0);
    }
    std::printf("queued_layers=%d batches=%d peak=0\n", kBatches * kRestores, kBatches);
}

/**
 * @brief Verify actual native target switches and exact nested composition after cropping.
 * @param host Graphics context used by the offscreen canvas.
 * @throws std::runtime_error If a layer used raster fallback or changed a channel.
 */
void CheckDeviceLayers(const HostContext& host) {
    Canvas                  gpu(97, 75, host);
    CPU::Image              image(97, 75);
    Canvas                  cpu(image);
    const CPU::GaussianBlur blur(3.25);
    const auto              contrast = CPU::ColorFilter::Contrast(1.25);
    Paint                   group, solid;
    group.SetContentBlur(&blur);
    group.SetLayerColorFilter(&contrast);
    group.SetOpacity(195);
    solid.SetColor(0x80402517);

    /*
     * Verify parent snapshots with a child in flight. Alternate dimensions
     * to invalidate both texture and retained mesh coordinates at each depth.
     */
    for (int frame = 0; frame < 9; ++frame) {
        const double            width = frame % 3 ? 63 : 61;
        const CPU::GaussianBlur exact(1.375, 3.5, CPU::BlurQuality::EXACT);
        const CPU::GaussianBlur mixed(1.75, 4.5);
        group.SetContentBlur(frame % 3 == 0 ? &exact : frame % 3 == 1 ? &mixed : &blur);
        for (auto* canvas : {&cpu, &gpu}) {
            canvas->Clear(0xff123456);
            canvas->DrawRect(0, 0, 18, 31, solid);
            canvas->SaveLayer({11, 12, width, 53}, group);
            canvas->DrawRect(7, 9, 32, 21, solid);
            canvas->SaveLayer({14, 17, 41, 39}, group);
            canvas->DrawRect(19 + frame, 23, 17, 19, solid);
            if (canvas == &gpu) {
                Check(gpu.Readback()->Row(23)[22] == 0xff123456, "Snapshot exposed child");
            }
            Check(canvas->Restore(), "Inner GPU layer");
            canvas->DrawRect(36, 28, 7, 22, solid);
            Check(canvas->Restore(), "Outer GPU layer");
        }
        const auto result = gpu.Readback();
        Check(std::ranges::equal(result->Pixels(), image.Pixels()), "Native nested crop mismatch");
    }
    Check(gpu.DeviceLayerCount() == 18, "Missing native device layer");
    std::printf("native_layers=%zu exact=9\n", gpu.DeviceLayerCount());
}

/**
 * @brief Check direct source replacements followed by incremental GPU draws and readback.
 * @param host Native graphics context under test.
 * @throws std::runtime_error On a changed pixel, channel order or submission failure.
 */
void CheckTransfers(const HostContext& host) {
    constexpr int kWidth = 321, kHeight = 181;
    Canvas        canvas(kWidth, kHeight, host);
    CPU::Image    image(kWidth, kHeight);
    Paint         copy, marker;
    copy.SetOperator(CPU::BlendOperator::SOURCE);
    marker.SetColor(0xff0c3265);
    std::array<double, 7> times{};

    /*
     * Odd dimensions exercise native row pitch. Vary every row, including
     * translucent colors and transparent holes over a nonzero destination.
     */
    for (int frame = -2; frame < int(times.size()); ++frame) {
        for (int y = 0; y < kHeight; ++y) {
            auto row = image.Row(y);
            for (int x = 0; x < kWidth; ++x) {
                const auto seed = unsigned(x + y * kWidth + frame) * 2654435761u;
                row[x]          = seed % 17 ? (0x80000000u | (seed & 0x007f7f7fu)) : 0;
            }
        }

        /*
         * Include source transfer, submission and queue completion.
         * Keep validation and the two warm-up frames outside the sample set.
         */
        const auto start = std::chrono::steady_clock::now();
        canvas.Clear(0xff241583);
        canvas.DrawImage(image, {}, copy);
        canvas.Wait();
        const auto end = std::chrono::steady_clock::now();
        if (frame >= 0) {
            times[frame] = std::chrono::duration<double, std::micro>(end - start).count();
        }
        canvas.DrawRect(3, 4, 1, 1, marker);
        image.Row(4)[3]   = 0xff0c3265;
        const auto result = canvas.Readback();
        for (int y = 0; y < kHeight; ++y) {
            Check(std::ranges::equal(result->Row(y), image.Row(y)), "Round-trip replacement");
        }
    }
    std::ranges::sort(times);
    std::printf("replacement 321x181 median_us=%.2f exact=9\n", times[times.size() / 2]);
}

/**
 * @brief Share paint and path values between software and device canvases.
 * @param host Native context borrowed through this test.
 * @throws std::runtime_error For binary coverage, cache or submission ordering errors.
 */
void CheckSharedCanvas(const HostContext& host) {
    static_assert(std::is_same_v<CPU::Canvas, Canvas> && std::is_same_v<CPU::Paint, Paint>);
    CPU::Canvas canvas(64, 32, host);
    CPU::Paint  paint;
    paint.SetAntialias(false);
    paint.SetColor(0xffffffff);
    CPU::Path path;
    path.AddRectangle({1.25, 2.25}, 12, 9);
    path.AddRectangle({4.25, 4.25}, 5, 5);
    paint.SetFillRule(CPU::FillRule::EVEN_ODD);
    canvas.Draw(path, paint);
    paint.SetColor(0xff00ff00);
    canvas.Draw(path, {17, 0}, paint);
    path.Clear();
    path.AddRectangle({0, 0}, 5, 5);
    canvas.Draw(path, {40, 0}, paint);
    const auto& pixels = canvas.Target();
    Check(
        canvas.GetInfo().target_ == CPU::CanvasTarget::GPU && canvas.GetBackend().has_value(),
        "Shared device canvas");
    Check(
        pixels.Row(3)[1] == 0xffffffff && !pixels.Row(4)[5] && pixels.Row(3)[18] == 0xff00ff00 &&
            !pixels.Row(4)[22] && pixels.Row(0)[40] == 0xff00ff00 && !pixels.Row(3)[48],
        "Binary holes, translation and mutation");
    for (int y = 0; y < 32; ++y) {
        for (auto value : pixels.Row(y)) {
            Check(
                (value >> 24) == 0 || (value >> 24) == 255,
                "Binary path produced partial coverage");
        }
    }

    /*
     * Isolated layers must see all previous device draws and preserve state on restore.
     */
    canvas.SaveLayer();
    canvas.Clear(0);
    canvas.DrawRect(0, 0, 1, 1, paint);
    Check(canvas.Restore(), "Layer restore");
    const auto result = canvas.Readback();
    Check(
        result->Row(0)[0] == 0xff00ff00 && result->Row(3)[1] == 0xffffffff, "Mixed drawing order");
    canvas.Clear();
    canvas.DrawRect(2, 3, 1, 1, paint);
    Check(
        canvas.Target().Row(3)[2] == 0xff00ff00 && !canvas.Target().Row(0)[0], "Clear and resume");
}

/**
 * @brief Compare repeated mesh draws with the same commands submitted one at a time.
 * @param host Native context borrowed through this test.
 * @throws std::runtime_error On ordering, color, subpixel phase or coverage differences.
 */
void CheckMeshReuse(const HostContext& host) {
    Canvas    batched(128, 128, host), direct(128, 128, host);
    CPU::Path shape;
    shape.MoveTo({1, 11});
    shape.CubicTo({1, 0}, {22, 0}, {22, 11});
    shape.CubicTo({22, 25}, {1, 25}, {1, 11});
    shape.Close();
    CPU::Image  pixels(128, 128);
    CPU::Canvas reference(pixels);
    Paint       paint;
    for (bool smooth : {false, true}) {
        paint.SetAntialias(smooth);
        /*
         * Reuse the outline across different coverage weights, fractional
         * phases and colors. The last grid starts partially outside the
         * target and moves into view, which rejects clipped mesh snapshots.
         */
        for (double phase : {0.0, 1.0, 0.25, -9.5}) {
            paint.SetOpacity(phase == 1.0 ? 137 : 255);
            batched.Clear();
            direct.Clear();
            reference.Clear();
            for (int i = 0; i < 25; ++i) {
                const CPU::Point at{(i % 5) * 24 + phase, double(i / 5 * 24)};
                paint.SetColor(i % 2 ? 0xffcccccc : 0x80800000);
                reference.Draw(shape, at, paint);
                batched.Draw(shape, at, paint);
                direct.Draw(shape, at, paint);
                direct.Flush();
            }
            batched.ResetStatus();
            const auto a = batched.Readback();
            direct.ResetStatus();
            const auto b = direct.Readback();
            /*
             * Both device canvases keep retained meshes, so a stale cache key
             * can affect them equally. Compare with the separate raster path.
             */
            for (int y = 0; y < 128; ++y) {
                const auto row = a->Row(y), expected = b->Row(y), cpu = pixels.Row(y);
                for (int x = 0; x < 128; ++x) {
                    for (int shift = 0; shift < 32; shift += 8) {
                        const int actual = int((row[x] >> shift) & 255);
                        const int single = int((expected[x] >> shift) & 255);
                        const int raster = int((cpu[x] >> shift) & 255);
                        Check(std::abs(actual - single) <= 1, "Mesh reuse changed coverage");
                        Check(std::abs(actual - raster) <= 1, "Retained mesh diverged from CPU");
                    }
                }
            }
        }
    }
}

/**
 * @brief Test feather geometry, hole handling, degeneracy and subpixel coverage.
 * @param host Native context borrowed through this test.
 * @throws std::runtime_error On a mismatch.
 */
void CheckPaths(const HostContext& host) {
    /*
     * Sloping edges exercise interpolation across the offset boundaries.
     */
    CPU::Path triangle;
    triangle.MoveTo({4.25, 4.25});
    triangle.LineTo({54.5, 11.25});
    triangle.LineTo({15.75, 46.75});
    triangle.Close();
    bool matches = CheckCoverage(host, triangle, CPU::FillRule::WINDING, false, true);
    matches &= CheckCoverage(host, triangle, CPU::FillRule::WINDING, true, true);

    CPU::Path quadratic;
    quadratic.MoveTo({3, 43});
    quadratic.QuadraticTo({31, 1}, {59, 43});
    quadratic.Close();
    matches &= CheckCoverage(host, quadratic, CPU::FillRule::WINDING, false, true);

    /*
     * Exercise axis-aligned holes, reflex corners and a self-intersecting contour.
     */
    CPU::Path ring;
    ring.AddRectangle({1.25, 2.5}, 54, 38);
    ring.AddRectangle({12.25, 9.75}, 19, 20);
    matches &= CheckCoverage(host, ring, CPU::FillRule::EVEN_ODD, false, false);
    CPU::Path concave;
    concave.MoveTo({4, 4});
    concave.LineTo({57, 9});
    concave.LineTo({28, 23});
    concave.LineTo({52, 44});
    concave.LineTo({7, 39});
    concave.Close();
    matches &= CheckCoverage(host, concave, CPU::FillRule::WINDING, false, true);
    CPU::Path bow;
    bow.MoveTo({3, 4});
    bow.LineTo({55, 46});
    bow.LineTo({5, 44});
    bow.LineTo({58, 5});
    bow.Close();
    matches &= CheckCoverage(host, bow, CPU::FillRule::EVEN_ODD, false, false);

    /*
     * Very narrow fills must not disappear at a half-pixel threshold.
     */
    Canvas canvas(19, 13, host);
    Paint  paint;
    paint.SetColor(0xffffffff);
    canvas.DrawRect({2.25, 3, 0.25, 7}, paint);
    Check(canvas.Readback()->Row(5)[2] == 0x40404040, "subpixel rectangle");
    Check(matches, "coverage deviation");
}

/**
 * @brief Compare cold and retained initialization and release the cache between live canvases.
 * @param host Borrowed native context with serialized submission.
 * @throws std::runtime_error If acquisition, reuse or resource retention fails.
 */
void CheckPipelineCache(HostContext host) {
    using Clock = std::chrono::steady_clock;
    PipelineCache cache;
    host.pipeline_cache_ = &cache;
    std::array<double, 5>   cold{}, warm{};
    const CPU::GaussianBlur blur(2.5);
    Paint                   layer, ink;
    layer.SetContentBlur(&blur);
    ink.SetColor(0xff3254a1);
    for (int i = 0; i < 5; ++i) {
        /*
         * Size changes must reuse compiled stages but never the target.
         * Keep the first canvas alive across eviction and a second draw.
         */
        const auto start = Clock::now();
        Canvas     first(37, 29, host);
        const auto built = Clock::now();
        Canvas     second(47 + i, 39, host);
        const auto reused = Clock::now();
        cold[i]           = std::chrono::duration<double, std::micro>(built - start).count();
        warm[i]           = std::chrono::duration<double, std::micro>(reused - built).count();
        Check(cache.Hits() == 1, "Pipeline reuse across target sizes");
        cache.Reset();
        Check(cache.Hits() == 0, "Pipeline eviction");
        first.Clear(0xff135724);
        second.Clear();
        second.SaveLayer(layer);
        second.DrawRect(4, 4, 30, 30, ink);
        Check(second.Restore(), "Retained pipeline layer restore");
        Check(second.Readback()->Row(19)[19] == 0xff3254a1, "Retained filter after eviction");
        first.ResetStatus();
        Check(first.Readback()->Row(8)[9] == 0xff135724, "Independent cached targets");
    }
    std::ranges::sort(cold);
    std::ranges::sort(warm);
    std::printf("pipeline_cache=5 cold_us=%.2f warm_us=%.2f\n", cold[2], warm[2]);
}

}

namespace XOS::Picasso::Benchmark {

/**
 * @brief Run drawing and readback checks through the selected adapter.
 * @param provider Borrowed context or automatic device selection.
 * @throws std::runtime_error On driver or pixel failure.
 */
void CheckDevice(const Xpu::HostContext& provider) {
    Xpu::PipelineCache cache;
    auto               host  = provider;
    const auto*        scope = std::getenv("PICASSO_TEST_SCOPE");
    if (host.IsExternal()) {
        CheckPipelineCache(host);
        host.pipeline_cache_ = &cache;
    }
    if (scope && std::string_view(scope) == "filters") {
        CheckEffects(host);
        return;
    }
    if (scope && std::string_view(scope) == "paint") {
        CheckSources(host);
        CheckTransformedPaint(host);
        CheckFilterChains(host);
        return;
    }
    CheckIsolation(host);
    CheckAlignedSources(host);
    CheckLayerOperators(host);
    if (scope && std::string_view(scope) == "aligned") {
        return;
    }
    CheckSharedFilters(host);
    CheckDeviceLayers(host);
    CheckLayerMotion(host);
    CheckLayerHalo(host);
    CheckLayerSampling(host);
    CheckRectangleBlur(host);
    CheckQueuedLayers(host);
    CheckBackdropInputs(host);
    CheckBackdropCrops(host);
    CheckBlurStrips(host);
    CheckTransfers(host);
    CheckPixels(host);
    CheckPaint(host);
    CheckDenseContours(host);
    CheckBinaryCenters(host);
    CheckRegions(host);
    CheckMeshReuse(host);
    CheckPaths(host);

    /*
     * Keep the original full capability gate as the default. A separate
     * isolation run verifies native passes even on incomplete backends.
     */
    if (scope && std::string_view(scope) == "isolation") {
        std::puts("scope=isolation");
        return;
    }
    if (scope && std::string_view(scope) == "images") {
        CheckImageFilters(host);
        return;
    }
    {
        Canvas binary(97, 83, host);
        Check(VerifyBinaryMasks(binary), "Device binary masks against Skia m144");
        std::puts("binary_viewports=1152");
    }
    CheckSharedCanvas(host);
    CheckSources(host);
    CheckTransformedPaint(host);
    CheckFilterChains(host);
    if (scope && std::string_view(scope) == "shared") {
        std::puts("scope=shared");
        return;
    }
    CheckEffects(host);
    CheckImageFilters(host);
}

}
