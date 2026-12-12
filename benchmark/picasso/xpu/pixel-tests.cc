/**
 * @file pixel-tests.cc
 * @brief Offscreen GPU geometry, state and pixel regression checks.
 */

#include "pixel-tests.h"
#include "../../../components/picasso/xpu/picasso-xpu.h"
#include "../../../components/picasso/core/canvas.h"
#include "../../../components/picasso/xpu/geometry/feather.h"
#include "../../../components/picasso/geometry/stroke.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>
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
             * A strictly convex circle must preserve every shared edge of its fan.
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
            Check(
                Detail::AppendFeather(mesh, path, CPU::FillRule::WINDING, 67, 53, 0xffffffff, 0.1),
                "Dense contour lost its feather");
            Check(mesh.size() == std::size_t(count + (count - 1) / 2), "Unexpected fan size");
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
                        Check(
                            alpha <= 128 && (smooth || alpha == 0 || alpha == 128), "Fan overlap");
                        Check(distance >= 20 || alpha == 128, "Fan crack");
                        Check(distance <= 22 || alpha == 0, "Fan exterior");
                    }
                }
            }
        }
    }
}

/**
 * @brief Compare the GPU coverage mask to independent Picasso area integration.
 * @param host Native context borrowed through this test.
 * @param path User-space geometry.
 * @param rule Contour rule.
 * @param stroke Whether to draw the pen outline.
 * @param feather Whether interpolation is expected near sloping edges.
 * @throws std::runtime_error On interior, seam or coverage error.
 */
void CheckCoverage(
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
    const auto geometry     = stroke ? CPU::Detail::BuildStrokeOutline(path, {}, 0.1, true) : path;
    const bool interpolated = Detail::AppendFeather(mesh, geometry, rule, 67, 53, 0xffffffff, 0.1);
    Check(
        interpolated == feather,
        stroke ? "Stroke mesh coverage"
               : (feather ? "Missing fill feather" : "Missing exact area integration"));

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
    Check(feather ? partial > 0 && peak <= 64 && total <= 2500 : peak <= 1, "coverage deviation");
}

/**
 * @brief Share paint and path values between software and device canvases.
 * @param host Native context borrowed through this test.
 * @throws std::runtime_error For binary coverage, cache or fallback ordering errors.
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
     * Software layers must see all previous device draws and preserve state on restore.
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
    Paint paint;
    for (bool smooth : {false, true}) {
        paint.SetAntialias(smooth);
        for (double phase : {0.0, 1.0, 0.25}) {
            batched.Clear();
            direct.Clear();
            for (int i = 0; i < 25; ++i) {
                const CPU::Point at{(i % 5) * 24 + phase, double(i / 5 * 24)};
                paint.SetColor(i % 2 ? 0xffcccccc : 0x80800000);
                batched.Draw(shape, at, paint);
                direct.Draw(shape, at, paint);
                direct.Flush();
            }
            batched.ResetStatus();
            const auto a = batched.Readback();
            direct.ResetStatus();
            const auto b = direct.Readback();
            for (int y = 0; y < 128; ++y) {
                const auto row = a->Row(y), expected = b->Row(y);
                for (int x = 0; x < 128; ++x) {
                    for (int shift = 0; shift < 32; shift += 8) {
                        const int delta =
                            int((row[x] >> shift) & 255) - int((expected[x] >> shift) & 255);
                        Check(std::abs(delta) <= 1, "Mesh reuse changed coverage");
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
     * Sloping edges exercise interpolated coverage across a triangle fan.
     */
    CPU::Path triangle;
    triangle.MoveTo({4.25, 4.25});
    triangle.LineTo({54.5, 11.25});
    triangle.LineTo({15.75, 46.75});
    triangle.Close();
    CheckCoverage(host, triangle, CPU::FillRule::WINDING, false, true);
    CheckCoverage(host, triangle, CPU::FillRule::WINDING, true, true);

    CPU::Path quadratic;
    quadratic.MoveTo({3, 43});
    quadratic.QuadraticTo({31, 1}, {59, 43});
    quadratic.Close();
    CheckCoverage(host, quadratic, CPU::FillRule::WINDING, false, true);

    /*
     * Exercise axis-aligned holes, reflex corners and a self-intersecting contour.
     */
    CPU::Path ring;
    ring.AddRectangle({1.25, 2.5}, 54, 38);
    ring.AddRectangle({12.25, 9.75}, 19, 20);
    CheckCoverage(host, ring, CPU::FillRule::EVEN_ODD, false, false);
    CPU::Path concave;
    concave.MoveTo({4, 4});
    concave.LineTo({57, 9});
    concave.LineTo({28, 23});
    concave.LineTo({52, 44});
    concave.LineTo({7, 39});
    concave.Close();
    CheckCoverage(host, concave, CPU::FillRule::WINDING, false, true);
    CPU::Path bow;
    bow.MoveTo({3, 4});
    bow.LineTo({55, 46});
    bow.LineTo({5, 44});
    bow.LineTo({58, 5});
    bow.Close();
    CheckCoverage(host, bow, CPU::FillRule::EVEN_ODD, false, false);

    /*
     * Very narrow fills must not disappear at a half-pixel threshold.
     */
    Canvas canvas(19, 13, host);
    Paint  paint;
    paint.SetColor(0xffffffff);
    canvas.DrawRect({2.25, 3, 0.25, 7}, paint);
    Check(canvas.Readback()->Row(5)[2] == 0x40404040, "subpixel rectangle");
}

}

namespace XOS::Picasso::Benchmark {

/**
 * @brief Run drawing and readback checks through the selected adapter.
 * @param host Borrowed context or automatic device selection.
 * @throws std::runtime_error On driver or pixel failure.
 */
void CheckDevice(const Xpu::HostContext& host) {
    CheckPixels(host);
    CheckPaint(host);
    CheckDenseContours(host);
    CheckSharedCanvas(host);
    CheckMeshReuse(host);
    CheckPaths(host);
}

}
