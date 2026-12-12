/**
 * @file skia-bench.cc
 * @brief Compares Picasso with a locally supplied Skia CPU raster build.
 */

#include "components/picasso/picasso.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkColorFilter.h"
#include "include/core/SkImage.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkPicture.h"
#include "include/core/SkPictureRecorder.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkGradientShader.h"
#include "include/effects/SkImageFilters.h"
#if defined(XOS_PICASSO_BENCH_SKIA_PATHOPS)
#include "include/pathops/SkPathOps.h"
#endif

#if defined(XOS_PICASSO_BENCH_SKIA_TEXT)
#include "include/core/SkData.h"
#include "include/core/SkFont.h"
#include "include/core/SkFontMgr.h"
#include "include/ports/SkFontMgr_mac_ct.h"
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iomanip>
#include <string_view>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using namespace XOS::Picasso;

/**
 * @brief Target dimensions and semitransparent test color in straight and premultiplied forms.
 */
constexpr int  kWidth            = 1280;
constexpr int  kHeight           = 720;
constexpr int  kIterations       = 128;
constexpr auto kTranslucentColor = 0x80402010u;
constexpr auto kSkColor          = SkColorSetARGB(128, 128, 64, 32);

/**
 * @brief Untimed warmup draws and timed batches per backend.
 */
constexpr int kWarmupDraws  = 8;
constexpr int kTimedBatches = 5;

/**
 * @brief Number of individual workloads observed below the requested performance floor.
 */
unsigned belowTarget = 0;

/**
 * @brief Records an individual timing without allowing faster cases to offset a slow case.
 * @param name Workload label.
 * @param times Picasso and Skia median elapsed times in microseconds.
 */
void ReportTiming(const char* name, const std::array<double, 2>& times) {
    const double ratio = times[1] / times[0];
    belowTarget += !(ratio >= 3);
    std::cout << name << " | Picasso " << times[0] << " us | Skia " << times[1]
              << " us | Skia/Picasso " << ratio << "x";
}

/**
 * @brief Measures steady-state operation time over five alternating samples.
 * @param first Picasso workload.
 * @param second Skia workload.
 * @param iterations Number of draws per sample.
 * @return Median microseconds per operation for each workload.
 */
std::array<double, 2> Measure(const auto& first, const auto& second, int iterations) {
    using Clock = std::chrono::steady_clock;
    std::array<double, kTimedBatches> a{};
    std::array<double, kTimedBatches> b{};

    /**
     * @brief Times the requested number of operations on one renderer.
     * @param draw Operation to measure.
     * @return Mean microseconds per operation in this sample.
     */
    const auto batch = [iterations](const auto& draw) {
        const auto start = Clock::now();
        for (int i = 0; i < iterations; ++i) {
            draw();
        }
        return std::chrono::duration<double, std::micro>(Clock::now() - start).count() / iterations;
    };
    for (int i = 0; i < kWarmupDraws; ++i) {
        first();
        second();
    }
    for (std::size_t sample = 0; sample < a.size(); ++sample) {
        /*
         * Alternate the run order to limit bias from threshold and temperature changes.
         */
        if (sample % 2 == 0) {
            a[sample] = batch(first);
            b[sample] = batch(second);
        } else {
            b[sample] = batch(second);
            a[sample] = batch(first);
        }
    }
    std::ranges::sort(a);
    std::ranges::sort(b);
    return {a[a.size() / 2], b[b.size() / 2]};
}

/**
 * @brief Computes the maximum independent channel error for one representative draw.
 * @param image Picasso destination.
 * @param reference Skia destination in the same pixel layout.
 * @return Maximum absolute byte difference across all channels.
 */
int MaximumError(const Image& image, const SkPixmap& reference) {
    int error = 0;
    for (int y = 0; y < image.Height(); ++y) {
        for (int x = 0; x < image.Width(); ++x) {
            const auto actual   = image.Pixels()[static_cast<std::size_t>(y) * image.Width() + x];
            const auto expected = *reference.addr32(x, y);
            for (unsigned shift = 0; shift < 32; shift += 8) {
                const int a = (actual >> shift) & 255;
                const int b = (expected >> shift) & 255;
                error       = std::max(error, std::abs(a - b));
            }
        }
    }
    return error;
}

/**
 * @brief Compares full-frame exact blur with the default CPU image filter over changing inputs.
 * @param surface Reference raster of benchmark dimensions.
 */
void MeasureBlurSweep(SkSurface& surface) {
    constexpr int kBatch = 4;
    Image         first(kWidth, kHeight), second(kWidth, kHeight), output(kWidth, kHeight);
    std::array<const Image*, 2> sources{&first, &second};
    std::array<SkPixmap, 2>     maps;
    std::uint32_t               state = 739127;
    for (int frame = 0; frame < 2; ++frame) {
        auto& source = frame == 0 ? first : second;
        auto  pixels = source.Pixels();
        for (int y = 0; y < kHeight; ++y) {
            for (int x = 0; x < kWidth; ++x) {
                state ^= state << 13;
                state ^= state >> 17;
                state ^= state << 5;
                const auto alpha = 64u + (state >> 26) + ((x / 41 + y / 77 + frame) % 2) * 128u;
                pixels[y * kWidth + x] =
                    (alpha << 24) | (((((state >> 16) & 255) * alpha) / 255) << 16) |
                    (((((state >> 8) & 255) * alpha) / 255) << 8) | ((state & 255) * alpha / 255);
            }
        }
        maps[frame] = SkPixmap(surface.imageInfo(), pixels.data(), source.RowBytes());
    }
    for (const double sigma : {2., 4., 8., 16., 32., 64., 128., 256.}) {
        BlurWorkspace      workspace;
        const GaussianBlur blur(sigma, BlurQuality::EXACT, BlurEdge::TRANSPARENT);
        SkPaint            paint;
        paint.setBlendMode(SkBlendMode::kSrc);
        paint.setImageFilter(SkImageFilters::Blur(sigma, sigma, SkTileMode::kDecal, nullptr));

        /*
         * Prepare one zero-copy image identity per draw so no filtered raster is reused.
         * The first two pairs validate both inputs. Measure warms eight pairs then times five
         * batches.
         */
        std::array<sk_sp<SkImage>, 2 + kWarmupDraws + kTimedBatches * kBatch> fresh;
        for (std::size_t i = 0; i < fresh.size(); ++i) {
            fresh[i] = SkImages::RasterFromPixmap(maps[i % 2], nullptr, nullptr);
            if (!fresh[i]) {
                throw std::runtime_error("Could not wrap a blur benchmark raster");
            }
        }
        std::size_t nativeFrame = 0, referenceFrame = 0;

        /**
         * @brief Refilters alternating pixels using retained work storage.
         */
        const auto native = [&] { blur.Apply(*sources[(nativeFrame++) % 2], output, workspace); };

        /**
         * @brief Filters a fresh raster identity backed by the same premultiplied bytes.
         */
        const auto reference = [&] {
            surface.getCanvas()->drawImage(
                fresh.at(referenceFrame++), 0, 0, SkSamplingOptions(), &paint);
        };
        int maximum = 0;
        for (int frame = 0; frame < 2; ++frame) {
            native();
            reference();
            SkPixmap view;
            if (!surface.peekPixels(&view)) {
                throw std::runtime_error("Could not read blur reference pixels");
            }
            maximum = std::max(maximum, MaximumError(output, view));
        }
        const auto times = Measure(native, reference, kBatch);
        const auto name  = "Exact blur sigma " + std::to_string(static_cast<int>(sigma));
        ReportTiming(name.c_str(), times);
        std::cout << " | max channel delta " << maximum << '\n';
    }
}

/**
 * @brief Checks pixels before reporting time for one rendering workload.
 * @param name Workload name.
 * @param image Picasso destination.
 * @param canvas Picasso canvas.
 * @param surface Skia CPU destination.
 * @param first Picasso workload.
 * @param second Skia workload.
 * @param iterations Operations per timed sample.
 */
void Compare(
    const char*  name,
    const Image& image,
    Canvas&      canvas,
    SkSurface&   surface,
    const auto&  first,
    const auto&  second,
    int          iterations = kIterations) {
    canvas.Clear();
    surface.getCanvas()->clear(SK_ColorTRANSPARENT);
    first();
    second();
    SkPixmap pixels;
    if (!surface.peekPixels(&pixels)) {
        throw std::runtime_error("Skia raster pixels are unavailable");
    }
    const int error = MaximumError(image, pixels);
    ReportTiming(name, Measure(first, second, iterations));
    std::cout << " | max byte delta " << error << '\n';
}

/**
 * @brief Compares matched premultiplied gradients under replacement blending.
 * @param image Picasso CPU target.
 * @param canvas Picasso drawing context.
 * @param surface Skia CPU target of the same extent.
 */
void CompareGradients(Image& image, Canvas& canvas, SkSurface& surface) {
    constexpr std::array<ColorStop, 4> kStops{
        {{0.0, 0xff204090}, {0.25, 0xffe0bc22}, {0.625, 0xff603030}, {1.0, 0xff2177cc}}
    };
    constexpr std::array<SkColor, 4> kColors{
        kStops[0].color_, kStops[1].color_, kStops[2].color_, kStops[3].color_};
    constexpr std::array<SkScalar, 4> kPositions{0.0f, 0.25f, 0.625f, 1.0f};
    auto&                             sk     = *surface.getCanvas();
    const auto                        bounds = SkRect::MakeWH(kWidth, kHeight);
    Paint                             drawPaint;
    drawPaint.SetOperator(BlendOperator::SOURCE);
    SkPaint paint;
    paint.setBlendMode(SkBlendMode::kSrc);

    /*
     * Both canvases receive identical colors, offsets, axes and pixel bounds.
     */
    /**
     * @brief Runs one gradient with matching paint and target dimensions.
     * @param name Workload label.
     * @param gradient Picasso shader.
     * @param shader Skia shader using the same stops.
     */
    const auto compare = [&](const char* name, const Gradient& gradient, sk_sp<SkShader> shader) {
        drawPaint.SetGradient(gradient);
        paint.setShader(std::move(shader));
        Compare(
            name,
            image,
            canvas,
            surface,
            [&] { canvas.DrawRect({0, 0, kWidth, kHeight}, drawPaint); },
            [&] { sk.drawRect(bounds, paint); },
            32);
    };
    constexpr SkPoint kHorizontal[]{
        {     0, 0},
        {kWidth, 0}
    };
    constexpr SkPoint kVertical[]{
        {0,       0},
        {0, kHeight}
    };
    constexpr SkPoint kDiagonal[]{
        {     0,       0},
        {kWidth, kHeight}
    };
    for (const auto& [name, axis] : std::array{
             std::pair{"Linear horizontal", kHorizontal},
             std::pair{  "Linear vertical",   kVertical},
             std::pair{  "Linear diagonal",   kDiagonal}
    }) {
        compare(
            name,
            Gradient::Linear({0, 0}, {axis[1].x(), axis[1].y()}, kStops),
            SkGradientShader::MakeLinear(
                axis, kColors.data(), kPositions.data(), kColors.size(), SkTileMode::kClamp));
    }
    compare(
        "Radial",
        Gradient::Radial({640, 360}, 0, {640, 360}, 400, kStops),
        SkGradientShader::MakeRadial(
            {640, 360},
            400,
            kColors.data(),
            kPositions.data(),
            kColors.size(),
            SkTileMode::kClamp));
    compare(
        "Conic",
        Gradient::Conic({640, 360}, 0.0, kStops),
        SkGradientShader::MakeSweep(640, 360, kColors.data(), kPositions.data(), kColors.size()));

    /**
     * @brief Includes shader construction and drawing as the origin changes every frame.
     * @param name Workload label.
     * @param native Creates the native gradient for the given offset.
     * @param reference Creates the matching reference shader.
     */
    const auto moving = [&](const char* name, const auto& native, const auto& reference) {
        unsigned a = 0, b = 0;
        Compare(
            name,
            image,
            canvas,
            surface,
            [&] {
                drawPaint.SetGradient(native(static_cast<int>(a++ % 32)));
                canvas.DrawRect({0, 0, kWidth, kHeight}, drawPaint);
            },
            [&] {
                paint.setShader(reference(static_cast<int>(b++ % 32)));
                sk.drawRect(bounds, paint);
            },
            16);
    };
    moving(
        "Linear diagonal, rebuilding shader",
        [&](int i) {
            return Gradient::Linear({i + 0.25, 0}, {kWidth + 0.25 + i, kHeight}, kStops);
        },
        [&](int i) {
            const SkPoint ends[]{
                {         i + 0.25f,       0},
                {kWidth + 0.25f + i, kHeight}
            };
            return SkGradientShader::MakeLinear(
                ends, kColors.data(), kPositions.data(), kColors.size(), SkTileMode::kClamp);
        });
    moving(
        "Radial, rebuilding shader",
        [&](int i) {
            const XOS::Picasso::Point c{640.25 + i, 360.25};
            return Gradient::Radial(c, 0, c, 400, kStops);
        },
        [&](int i) {
            return SkGradientShader::MakeRadial(
                {640.25f + i, 360.25f},
                400,
                kColors.data(),
                kPositions.data(),
                kColors.size(),
                SkTileMode::kClamp);
        });
    moving(
        "Conic, rebuilding shader",
        [&](int i) { return Gradient::Conic({640.25 + i, 360.25}, 0, kStops); },
        [&](int i) {
            return SkGradientShader::MakeSweep(
                640.25f + i, 360.25f, kColors.data(), kPositions.data(), kColors.size());
        });
}

#if defined(XOS_PICASSO_BENCH_SKIA_PATHOPS)
/**
 * @brief Reports coverage disagreement relative to pixels touched by either white path.
 * @param image Result of drawing the native intersection.
 * @param reference Result of drawing the corresponding reference intersection.
 */
void ReportPathCoverage(const Image& image, const SkPixmap& reference) {
    unsigned changed = 0, touched = 0, maximum = 0;
    for (int y = 0; y < image.Height(); ++y) {
        const auto row = image.Row(y);
        for (int x = 0; x < image.Width(); ++x) {
            const unsigned a = row[x] >> 24;
            const unsigned b = *reference.addr32(x, y) >> 24;
            changed += a != b;
            touched += (a | b) != 0;
            maximum = std::max(maximum, std::max(a, b) - std::min(a, b));
        }
    }
    std::cout << " | max byte delta " << maximum << " | changed coverage pixels " << changed << '/'
              << touched << '\n';
}

/**
 * @brief Times overlapping path intersection and checks it by rendering each result.
 * @param image Picasso CPU target.
 * @param canvas Picasso drawing context.
 * @param surface Skia CPU target of the same extent.
 */
void ComparePathBoolean(Image& image, Canvas& canvas, SkSurface& surface) {
    /**
     * @brief Times equivalent boolean operations and compares the rendered interiors.
     * @param name Benchmark case name.
     * @param a First Picasso input.
     * @param b Second Picasso input.
     * @param sa First Skia input, corresponding to a.
     * @param sb Second Skia input, corresponding to b.
     * @param operation Picasso operation to apply.
     * @param referenceOperation Equivalent Skia operation.
     */
    const auto compare = [&](const char*   name,
                             const Path&   a,
                             const Path&   b,
                             const SkPath& sa,
                             const SkPath& sb,
                             PathOperation operation,
                             SkPathOp      referenceOperation) {
        auto result   = CombinePaths(a, b, operation);
        auto skResult = Op(sa, sb, referenceOperation);
        if (!skResult) {
            throw std::runtime_error("Skia path intersection failed");
        }
        canvas.Clear();
        surface.getCanvas()->clear(SK_ColorTRANSPARENT);
        Paint drawPaint;
        drawPaint.SetColor(0xffffffffu);
        canvas.Draw(result, drawPaint);
        SkPaint paint;
        paint.setAntiAlias(true);
        paint.setColor(SK_ColorWHITE);
        surface.getCanvas()->drawPath(*skResult, paint);
        SkPixmap actual;
        if (!surface.peekPixels(&actual)) {
            throw std::runtime_error("Skia path result is unavailable");
        }
        const auto times = Measure(
            [&] { result = CombinePaths(a, b, operation); },
            [&] { skResult = Op(sa, sb, referenceOperation); },
            128);
        ReportTiming(name, times);
        ReportPathCoverage(image, actual);
    };

    /*
     * Axis-aligned shapes exercise UI clipping. The second case contains real
     * cubic crossings and passes the same control points to both libraries.
     */
    Path a;
    Path b;
    a.AddRectangle({16, 32}, 300, 240);
    b.AddRectangle({170, 120}, 280, 230);
    SkPathBuilder builder;
    builder.addRect(SkRect::MakeXYWH(16, 32, 300, 240));
    const auto sa = builder.detach();
    builder.addRect(SkRect::MakeXYWH(170, 120, 280, 230));
    const auto sb = builder.detach();
    compare("Rect intersection", a, b, sa, sb, PathOperation::INTERSECTION, kIntersect_SkPathOp);
    compare(
        "Rect reverse difference",
        a,
        b,
        sa,
        sb,
        PathOperation::REVERSE_DIFFERENCE,
        kReverseDifference_SkPathOp);
    compare("Rect union", a, b, sa, sb, PathOperation::UNION, kUnion_SkPathOp);
    compare("Rect difference", a, b, sa, sb, PathOperation::DIFFERENCE, kDifference_SkPathOp);
    compare("Rect xor", a, b, sa, sb, PathOperation::XOR, kXOR_SkPathOp);

    /**
     * @brief Builds matching cubic contours with one horizontal offset.
     * @param x Horizontal position of the first point.
     * @param path Picasso operand to replace.
     */
    const auto curved = [](int x, Path& path) {
        path.Clear();
        path.MoveTo({double(x), 32});
        path.CubicTo({x + 980.0, 290}, {x + 185.0, 720}, {x + 280.0, 440});
        path.CubicTo({x - 240.0, 250}, {x + 80.0, 260}, {double(x), 32});
        path.Close();
    };

    /**
     * @brief Writes matching controls to a reference path builder.
     * @param x Horizontal position of the initial point.
     * @param skPath Empty builder to receive the closed path.
     */
    const auto referenceCurve = [](int x, SkPathBuilder& skPath) {
        skPath.moveTo(x, 32)
            .cubicTo(x + 980, 290, x + 185, 720, x + 280, 440)
            .cubicTo(x - 240, 250, x + 80, 260, x, 32)
            .close();
    };
    curved(290, a);
    referenceCurve(290, builder);
    const auto ca = builder.detach();
    curved(470, b);
    referenceCurve(470, builder);
    compare(
        "Cubic intersection",
        a,
        b,
        ca,
        builder.detach(),
        PathOperation::INTERSECTION,
        kIntersect_SkPathOp);

    /*
     * Rebuild both operands over a repeating animation cycle. Cached results
     * can be reused here. Measure unique input pairs separately below.
     */
    unsigned              phaseA = 0, phaseB = 0;
    Path                  changing;
    SkPathBuilder         moving;
    std::optional<SkPath> changingReference;
    const auto            native = [&] {
        const int phase = static_cast<int>(phaseA++ % 31);
        curved(290 + phase, a);
        curved(470 - phase, b);
        changing = a.Combine(b, PathOperation::INTERSECTION);
    };
    const auto reference = [&] {
        const int phase = static_cast<int>(phaseB++ % 31);
        referenceCurve(290 + phase, moving);
        const auto left = moving.detach();
        referenceCurve(470 - phase, moving);
        changingReference = Op(left, moving.detach(), kIntersect_SkPathOp);
    };
    const auto times = Measure(native, reference, 128);
    phaseA = phaseB = 7;
    native();
    reference();
    if (!changingReference) {
        throw std::runtime_error("Skia could not intersect changing paths");
    }
    canvas.Clear();
    surface.getCanvas()->clear(SK_ColorTRANSPARENT);
    Paint fill;
    fill.SetColor(0xffffffffu);
    canvas.Draw(changing, fill);
    SkPaint ink;
    ink.setAntiAlias(true);
    ink.setColor(SK_ColorWHITE);
    surface.getCanvas()->drawPath(*changingReference, ink);
    SkPixmap actual;
    if (!surface.peekPixels(&actual)) {
        throw std::runtime_error("Changing path pixels unavailable");
    }
    ReportTiming("Cubic intersection, changing both paths", times);
    ReportPathCoverage(image, actual);

    /*
     * No pair repeats during the timed batches. A common translation keeps
     * the intersection difficulty comparable while defeating result reuse.
     */
    phaseA = phaseB  = 0;
    const auto fresh = [&] {
        const int shift = static_cast<int>(++phaseA);
        curved(290 + shift, a);
        curved(470 + shift, b);
        changing = a.Combine(b, PathOperation::INTERSECTION);
    };
    const auto freshReference = [&] {
        const int shift = static_cast<int>(++phaseB);
        referenceCurve(290 + shift, moving);
        const auto left = moving.detach();
        referenceCurve(470 + shift, moving);
        changingReference = Op(left, moving.detach(), kIntersect_SkPathOp);
    };
    const auto freshTimes = Measure(fresh, freshReference, 128);
    if (!changingReference || phaseA != phaseB || changing.Commands().empty()) {
        throw std::runtime_error("Fresh cubic intersection failed");
    }
    ReportTiming("Cubic intersection, unique inputs", freshTimes);
    phaseA = phaseB = 6;
    fresh();
    freshReference();
    canvas.Clear();
    surface.getCanvas()->clear(SK_ColorTRANSPARENT);
    canvas.Draw(changing, fill);
    surface.getCanvas()->drawPath(*changingReference, ink);
    if (!surface.peekPixels(&actual)) {
        throw std::runtime_error("Fresh path pixels unavailable");
    }
    ReportPathCoverage(image, actual);

    /*
     * Use the same convex cubic controls in both engines so a rectangle clips
     * through the original Bézier instead of comparing different primitives.
     */
    a.Clear();
    a.MoveTo({90, 20});
    a.CubicTo({140, 20}, {170, 60}, {170, 100});
    a.CubicTo({170, 140}, {140, 180}, {90, 180});
    a.CubicTo({40, 180}, {10, 140}, {10, 100});
    a.CubicTo({10, 60}, {40, 20}, {90, 20});
    a.Close();
    builder.moveTo(90, 20)
        .cubicTo(140, 20, 170, 60, 170, 100)
        .cubicTo(170, 140, 140, 180, 90, 180)
        .cubicTo(40, 180, 10, 140, 10, 100)
        .cubicTo(10, 60, 40, 20, 90, 20)
        .close();
    const auto convex = builder.detach();
    b.Clear();
    b.AddRectangle({60, 0}, 200, 200);
    builder.addRect(SkRect::MakeXYWH(60, 0, 200, 200));
    compare(
        "Convex cubic and rectangle intersection",
        a,
        b,
        convex,
        builder.detach(),
        PathOperation::INTERSECTION,
        kIntersect_SkPathOp);
}

#endif

/**
 * @brief Measures capture and replay of the same 96 translated, clipped UI rectangles.
 * @param image Native output used for pixel comparison.
 * @param canvas Native destination.
 * @param surface Reference destination at the same dimensions.
 */
void CompareRecording(Image& image, Canvas& canvas, SkSurface& surface) {
    Paint paint;
    paint.SetColor(kTranslucentColor);
    SkPaint ink;
    ink.setColor(kSkColor);
    ink.setAntiAlias(true);
    const auto record = [&] {
        CanvasRecorder list(kWidth, kHeight);
        auto*          target = list.GetCanvas();
        target->Save();
        target->Concat({.tx_ = 2, .ty_ = 3});
        target->Clip(Region(PixelRect{0, 0, 1000, 680}));
        for (int i = 0; i < 96; ++i) {
            target->DrawRect((i % 12) * 80, (i / 12) * 64, 53, 36, paint);
        }
        target->Restore();
        return list.Finish();
    };
    const auto skRecord = [&] {
        SkPictureRecorder list;
        auto*             target = list.beginRecording(kWidth, kHeight);
        target->save();
        target->translate(2, 3);
        target->clipRect(SkRect::MakeLTRB(-2, -3, 998, 677));
        for (int i = 0; i < 96; ++i) {
            target->drawRect(SkRect::MakeXYWH((i % 12) * 80, (i / 12) * 64, 53, 36), ink);
        }
        target->restore();
        return list.finishRecordingAsPicture();
    };
    auto native = record();
    auto ref    = skRecord();
    ReportTiming(
        "Picture recording", Measure([&] { native = record(); }, [&] { ref = skRecord(); }, 64));
    std::cout << '\n';
    Compare(
        "Picture playback",
        image,
        canvas,
        surface,
        [&] { native.Replay(canvas); },
        [&] { surface.getCanvas()->drawPicture(ref); },
        64);
}

/**
 * @brief Consumes every output pixel so page faults and memory reads enter the timing.
 * @param pixels Packed result of the just-completed draw.
 * @return Sum of native unsigned words.
 */
std::uint64_t SumPixels(std::span<const std::uint32_t> pixels) {
    std::uint64_t result = 0;
    for (const auto pixel : pixels) {
        result += pixel;
    }
    return result;
}

/**
 * @brief Compares image filtering on the same premultiplied CPU pixels.
 * @param image Picasso destination raster.
 * @param canvas Picasso drawing context.
 * @param surface Skia CPU target of the same extent.
 * @param source Premultiplied source image.
 * @param skImage Matching immutable Skia image.
 */
void CompareEffects(
    Image&       image,
    Canvas&      canvas,
    SkSurface&   surface,
    const Image& source,
    SkImage&     skImage) {
    /*
     * The exact Gaussian and Skia's default filter are independently rendered
     * and compared. Both apply equal sigmas and transparent edge extension.
     */
    const GaussianBlur exact(2.0, BlurQuality::EXACT, BlurEdge::TRANSPARENT);
    auto&              sk = *surface.getCanvas();
    SkPaint            paint;
    paint.setBlendMode(SkBlendMode::kSrc);
    paint.setImageFilter(SkImageFilters::Blur(2.0f, 2.0f, SkTileMode::kDecal, nullptr));
    Compare(
        "Image blur sigma 2, same image",
        image,
        canvas,
        surface,
        [&] { exact.Apply(source, image); },
        [&] { sk.drawImage(&skImage, 0, 0, SkSamplingOptions(), &paint); },
        8);

    /*
     * Include subsequent full-buffer access and a write through an existing pointer
     * on both sides. The checksum is consumed on every iteration.
     */
    Image      skBacking(image.Width(), image.Height(), 0);
    const auto nativeWords = image.Pixels();
    const auto skWords     = skBacking.Pixels();
    const auto readback =
        SkSurfaces::WrapPixels(surface.imageInfo(), skWords.data(), skBacking.RowBytes());
    if (!readback) {
        throw std::runtime_error("Could not wrap the writable reference surface");
    }
    volatile std::uint64_t observed = 0;
    Compare(
        "Image blur sigma 2, edit output and read every pixel",
        image,
        canvas,
        *readback,
        [&] {
            nativeWords[nativeWords.size() / 3] ^= 0x0000ff00u;
            exact.Apply(source, image);
            observed = SumPixels(nativeWords);
        },
        [&] {
            readback->notifyContentWillChange(SkSurface::kRetain_ContentChangeMode);
            skWords[skWords.size() / 3] ^= 0x0000ff00u;
            readback->getCanvas()->drawImage(&skImage, 0, 0, SkSamplingOptions(), &paint);
            observed = SumPixels(skWords);
        },
        16);
    (void)observed;

    /*
     * Exercise the full reference-image check with independently varying opaque pixels.
     * Each side reuses the same source object for every timed draw.
     */
    Image         dense(source.Width(), source.Height());
    std::uint32_t random = 0x91762db3u;
    for (auto& pixel : dense.Pixels()) {
        random ^= random << 13;
        random ^= random >> 17;
        random ^= random << 5;
        pixel = 0xff000000u | (random & 0xffffffu);
    }
    const SkPixmap denseMap(
        skImage.imageInfo(), std::as_const(dense).Pixels().data(), dense.RowBytes());
    const auto skDense = SkImages::RasterFromPixmapCopy(denseMap);
    if (!skDense) {
        throw std::runtime_error("Could not create the dense reference image");
    }
    Compare(
        "Image blur sigma 2, dense mutable image",
        image,
        canvas,
        surface,
        [&] { exact.Apply(dense, image); },
        [&] { sk.drawImage(skDense, 0, 0, SkSamplingOptions(), &paint); },
        16);

    Image tracked(source.Width(), source.Height());
    source.CopyTo(tracked);
    tracked.UsePixelNotifications();
    Compare(
        "Image blur sigma 2, notified image",
        image,
        canvas,
        surface,
        [&] { exact.Apply(tracked, image); },
        [&] { sk.drawImage(&skImage, 0, 0, SkSamplingOptions(), &paint); },
        32);
    const ImageSnapshot snapshot(source);
    Compare(
        "Image blur sigma 2, immutable snapshot",
        image,
        canvas,
        surface,
        [&] { exact.Apply(snapshot, image); },
        [&] { sk.drawImage(&skImage, 0, 0, SkSamplingOptions(), &paint); },
        32);

    /*
     * A fresh SkImage identity prevents its filtered result from being reused.
     * Wrapper creation shares the same immutable source bytes and copies no pixels.
     */
    Image changing(source.Width(), source.Height(), 0);
    source.CopyTo(changing);
    const SkPixmap pixels(skImage.imageInfo(), source.Pixels().data(), source.RowBytes());
    Compare(
        "Image blur sigma 2, fresh image",
        image,
        canvas,
        surface,
        [&] { exact.Apply(changing, image); },
        [&] {
            const auto fresh = SkImages::RasterFromPixmap(pixels, nullptr, nullptr);
            if (!fresh) {
                throw std::runtime_error("Skia could not wrap the blur source");
            }
            sk.drawImage(fresh.get(), 0, 0, SkSamplingOptions(), &paint);
        },
        8);

    /*
     * The retained-handle case returns a drawable raster on both sides.
     * It excludes all writes to the presentation surface.
     */
    std::shared_ptr<const Image> held;
    sk_sp<SkImage>               skHeld;
    SkIRect                      subset;
    SkIPoint                     offset;
    const auto                   bounds = SkIRect::MakeWH(image.Width(), image.Height());
    const auto                   times  = Measure(
        [&] { held = exact.Apply(snapshot); },
        [&] {
            skHeld = SkImages::MakeWithFilter(
                sk_ref_sp(&skImage), paint.getImageFilter(), bounds, bounds, &subset, &offset);
        },
        8);
    if (!held || !skHeld || !skHeld->bounds().contains(subset)) {
        throw std::runtime_error("Invalid retained blur subset");
    }
    sk.clear(SK_ColorTRANSPARENT);
    SkPaint copy;
    copy.setBlendMode(SkBlendMode::kSrc);
    sk.drawImageRect(
        skHeld,
        SkRect::Make(subset),
        SkRect::MakeXYWH(offset.x(), offset.y(), subset.width(), subset.height()),
        SkSamplingOptions(),
        &copy,
        SkCanvas::kStrict_SrcRectConstraint);
    SkPixmap filtered;
    if (!surface.peekPixels(&filtered)) {
        throw std::runtime_error("Retained blur has no readable target");
    }
    ReportTiming("Image blur sigma 2, retained result handle", times);
    std::cout << " | max byte delta " << MaximumError(*held, filtered) << '\n';

    /*
     * Two immutable reference frames differ at exactly one unsampled pixel.
     * Increment the native version after changing that same pixel through its old span.
     */
    Image alternate(source.Width(), source.Height());
    source.CopyTo(alternate);
    const auto y        = source.Height() / 3;
    const auto x        = source.Width() / 3;
    alternate.Row(y)[x] = 0xff804020;
    const SkPixmap alternatePixels(
        skImage.imageInfo(), std::as_const(alternate).Pixels().data(), alternate.RowBytes());
    const auto original = source.Row(y)[x];
    auto       row      = tracked.Row(y);
    unsigned   phase = 0, skPhase = 0;
    Compare(
        "Image blur sigma 2, changing pixels",
        image,
        canvas,
        surface,
        [&] {
            row[x] = (phase++ & 1) ? original : 0xff804020;
            tracked.NotifyPixelsChanged();
            exact.Apply(tracked, image);
        },
        [&] {
            const auto frame = SkImages::RasterFromPixmap(
                (skPhase++ & 1) ? pixels : alternatePixels, nullptr, nullptr);
            sk.drawImage(frame.get(), 0, 0, SkSamplingOptions(), &paint);
        },
        8);

    /*
     * Both color transforms use the same fixed coefficients in straight
     * color space and return to premultiplied output.
     */
    constexpr float r = 54.0f / 256.0f;
    constexpr float g = 183.0f / 256.0f;
    constexpr float b = 19.0f / 256.0f;
    constexpr float kMatrix[]{r, g, b, 0, 0, r, g, b, 0, 0, r, g, b, 0, 0, 0, 0, 0, 1, 0};
    const auto      gray = ColorFilter::Grayscale();
    paint.setImageFilter(nullptr);
    paint.setColorFilter(SkColorFilters::Matrix(kMatrix));
    Compare(
        "Grayscale image",
        image,
        canvas,
        surface,
        [&] { gray.Apply(source, image); },
        [&] { sk.drawImage(&skImage, 0, 0, SkSamplingOptions(), &paint); },
        32);
}

#if defined(XOS_PICASSO_BENCH_SKIA_TEXT)
/**
 * @brief Checks cached masks against one vector fill at fractional baselines and tight line
 * spacing.
 * @param cache Face and glyph caches for the measured font.
 */
void CheckLabelCoverage(GlyphCache& cache) {
    Image  cached(258, 128), reference(258, 128);
    Canvas fast(cached), vector(reference);
    for (const auto mode : {Antialias::GRAY, Antialias::NONE}) {
        for (const TextOptions options : {
                 TextOptions{.size_ = 16, .max_width_ = 72, .line_height_ = 12},
                 TextOptions{.size_ = 16, .max_width_ = 240, .line_height_ = 12},
                 TextOptions{.size_ = 17.5, .max_width_ = 196}
        }) {
            constexpr std::array<XOS::Picasso::Point, 4> kBaselines{
                {{3, 20}, {-1.25, 17.5}, {5.5, 19.25}, {3.125, 21.25}}
            };
            for (const auto baseline : kBaselines) {
                Paint ink;
                ink.SetColor(0xff526a8e);
                ink.SetOpacity(177);
                ink.SetAntialias(mode);
                for (const auto text :
                     {"JWi jAV\nÅngström 0123 gj",
                      "JWi jAV\nÅngström 0123 gW",
                      "JWi jAV",
                      "JWi jjAV Å",
                      "JWi jjAV Å 0123",
                      "Baseline gMW 0123 Ångström",
                      "l",
                      "lll",
                      "   "}) {
                    fast.Clear(0xcc314166);
                    vector.Clear(0xcc314166);
                    fast.DrawText(text, baseline, cache, ink, options);
                    vector.DrawText(TextLayout(text, cache, options), baseline, ink);
                    if (!std::ranges::equal(cached.Pixels(), reference.Pixels())) {
                        throw std::runtime_error(
                            "Cached glyph coverage differs from the combined vector path");
                    }
                }
            }
        }
    }
}

/**
 * @brief Compares logical wrapping and simple Latin text rendering with the same TrueType bytes.
 * @param path Path to a single TrueType font with horizontal metrics and glyf outlines.
 * @param image Picasso comparison raster.
 * @param canvas Picasso drawing context.
 * @param surface Reference raster surface of identical size and format.
 */
void CompareText(const char* path, Image& image, Canvas& canvas, SkSurface& surface) {
    const auto data = SkData::MakeFromFileName(path);
    if (!data) {
        throw std::runtime_error("Could not read the benchmark font");
    }
    const auto typeface = SkFontMgr_New_CoreText(nullptr)->makeFromData(data);
    if (!typeface) {
        throw std::runtime_error("Could not open the same font in Skia");
    }
    TrueTypeFont face({data->bytes(), data->size()});
    GlyphCache   cache(face);
    CheckLabelCoverage(cache);
    SkFont skFont(typeface, 16);
    skFont.setHinting(SkFontHinting::kNone);
    skFont.setLinearMetrics(true);
    skFont.setSubpixel(true);
    skFont.setBaselineSnap(false);

    /*
     * An unspaced, variable-width label breaks at scalar boundaries on both sides. The
     * reference batches glyph lookups and reuses its buffers for each new measurement.
     */
    constexpr std::string_view           kLabel = "WrapiMW0123WrapiMW0123WrapiMW0123WrapiMW0123";
    std::array<SkGlyphID, kLabel.size()> glyphs{};
    std::array<SkScalar, kLabel.size()>  advances{};
    for (const int width : {72, 240}) {
        const TextOptions options{
            .size_ = 16, .max_width_ = static_cast<double>(width), .line_height_ = 20};
        TextMetrics measured, reference;
        const auto  first  = [&] { measured = TextLayout::Measure(kLabel, cache, options); };
        const auto  second = [&] {
            const auto count =
                skFont.textToGlyphs(kLabel.data(), kLabel.size(), SkTextEncoding::kUTF8, glyphs);
            skFont.getWidths({glyphs.data(), count}, {advances.data(), count});
            reference             = {};
            reference.line_count_ = 1;
            double pen            = 0;
            for (const auto advance : std::span(advances).first(count)) {
                if (pen > 0 && pen + advance > width) {
                    reference.width_ = std::max(reference.width_, pen);
                    ++reference.line_count_;
                    pen = 0;
                }
                pen += advance;
            }
            reference.width_  = std::max(reference.width_, pen);
            reference.height_ = reference.line_count_ * 20;
        };
        char label[48];
        std::snprintf(label, sizeof(label), "Measure text, width %d", width);
        ReportTiming(label, Measure(first, second, 4096));
        std::cout << " | lines " << measured.line_count_ << "/" << reference.line_count_
                  << " | width delta " << std::abs(measured.width_ - reference.width_) << '\n';
        if (measured.line_count_ != reference.line_count_ ||
            measured.height_ != reference.height_ ||
            std::abs(measured.width_ - reference.width_) > 0.05) {
            throw std::runtime_error("Text measurement differs between the two fonts");
        }
    }

    Paint paint;
    paint.SetColor(0xff526a8e);
    SkPaint ink;
    ink.setAntiAlias(true);
    ink.setColor(0xff526a8e);
    const auto drawSkia = [&] {
        surface.getCanvas()->drawSimpleText(
            kLabel.data(), kLabel.size(), SkTextEncoding::kUTF8, 6, 30, skFont, ink);
    };
    Compare(
        "Draw repeated UTF-8 label",
        image,
        canvas,
        surface,
        [&] { canvas.DrawText(kLabel, {6, 30}, cache, paint); },
        drawSkia,
        32);
    std::string label(kLabel), skLabel(kLabel);
    unsigned    frame = 0, skFrame = 0;
    Compare(
        "Draw changing UTF-8 label",
        image,
        canvas,
        surface,
        [&] {
            label.back() = static_cast<char>('0' + frame++ % 10);
            canvas.DrawText(label, {6, 30}, cache, paint);
        },
        [&] {
            skLabel.back() = static_cast<char>('0' + skFrame++ % 10);
            surface.getCanvas()->drawSimpleText(
                skLabel.data(), skLabel.size(), SkTextEncoding::kUTF8, 6, 30, skFont, ink);
        },
        32);
}
#endif

}

/**
 * @brief Compares opaque and translucent CPU raster workloads on equal-sized targets.
 * @param argc Command-line argument count.
 * @param argv Optional --pathops, --blur-sweep or --require-3x to enforce the
 * speed floor.
 * @return Success if every enabled requirement passes.
 */
int main(int argc, char* argv[]) {
    bool enforce   = false;
    bool blurSweep = false;
#if defined(XOS_PICASSO_BENCH_SKIA_PATHOPS)
    bool pathOps = false;
#endif
#if defined(XOS_PICASSO_BENCH_SKIA_TEXT)
    const char* fontPath = nullptr;
#endif
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--require-3x") {
            enforce = true;
#if defined(XOS_PICASSO_BENCH_SKIA_PATHOPS)
        } else if (std::string_view(argv[i]) == "--pathops") {
            pathOps = true;
#endif
        } else if (std::string_view(argv[i]) == "--blur-sweep") {
            blurSweep = true;
#if defined(XOS_PICASSO_BENCH_SKIA_TEXT)
        } else if (std::string_view(argv[i]) == "--font" && i + 1 < argc) {
            fontPath = argv[++i];
#endif
        } else {
            std::cerr << "Unrecognized or incomplete option: " << argv[i] << '\n';
            return 2;
        }
    }
    const auto info =
        SkImageInfo::Make(kWidth, kHeight, kBGRA_8888_SkColorType, kPremul_SkAlphaType);
    const auto reference = SkSurfaces::Raster(info);
    if (!reference) {
        return EXIT_FAILURE;
    }
    if (blurSweep) {
        std::cout << std::fixed << std::setprecision(3);
        MeasureBlurSweep(*reference);
        return enforce && belowTarget ? EXIT_FAILURE : EXIT_SUCCESS;
    }
    auto&  sk = *reference->getCanvas();
    Image  image(kWidth, kHeight);
    Canvas canvas(image);
#if defined(XOS_PICASSO_BENCH_SKIA_PATHOPS)
    if (pathOps) {
        std::cout << std::fixed << std::setprecision(3);
        ComparePathBoolean(image, canvas, *reference);
        return enforce && belowTarget ? EXIT_FAILURE : EXIT_SUCCESS;
    }
#endif
    Paint drawPaint;
    drawPaint.SetColor(kTranslucentColor);
    SkPaint paint;
    paint.setColor(kSkColor);
    paint.setAntiAlias(true);
    std::cout << std::fixed << std::setprecision(2);

    Compare(
        "Aligned translucent rect",
        image,
        canvas,
        *reference,
        [&] { canvas.DrawRect(0, 0, kWidth, kHeight, drawPaint); },
        [&] { sk.drawRect(SkRect::MakeWH(kWidth, kHeight), paint); });

    /*
     * Both libraries receive a reusable rectangle-shaped path with exactly the same edges.
     */
    Path rectangle;
    rectangle.AddRectangle({0.25, 0.25}, kWidth - 0.5, kHeight - 0.5);
    SkPathBuilder rectangleBuilder;
    rectangleBuilder.moveTo(0.25f, 0.25f)
        .lineTo(kWidth - 0.25f, 0.25f)
        .lineTo(kWidth - 0.25f, kHeight - 0.25f)
        .lineTo(0.25f, kHeight - 0.25f)
        .close();
    const auto skRectangle = rectangleBuilder.detach();
    Compare(
        "Fractional rect path AA",
        image,
        canvas,
        *reference,
        [&] { canvas.Draw(rectangle, drawPaint); },
        [&] { sk.drawPath(skRectangle, paint); });

    Path path;
    path.MoveTo({80.25, 40.5});
    path.CubicTo({680.5, 25.0}, {1100.0, 710.0}, {300.5, 650.25});
    path.CubicTo({5.0, 400.0}, {50.5, 180.5}, {80.25, 40.5});
    path.Close();
    SkPathBuilder builder;
    builder.moveTo(80.25f, 40.5f)
        .cubicTo(680.5f, 25.0f, 1100.0f, 710.0f, 300.5f, 650.25f)
        .cubicTo(5.0f, 400.0f, 50.5f, 180.5f, 80.25f, 40.5f)
        .close();
    const auto skPath = builder.detach();
    Compare(
        "Cubic path AA",
        image,
        canvas,
        *reference,
        [&] { canvas.Draw(path, drawPaint); },
        [&] { sk.drawPath(skPath, paint); });
    drawPaint.SetAntialias(false);
    paint.setAntiAlias(false);
    Compare(
        "Cubic path binary",
        image,
        canvas,
        *reference,
        [&] { canvas.Draw(path, drawPaint); },
        [&] { sk.drawPath(skPath, paint); });

    /*
     * Vary each source pixel's alpha. Match nearest sampling at integer placement.
     */
    Image      source(kWidth, kHeight);
    const auto sourcePixels = source.Pixels();
    for (std::size_t index = 0; index < sourcePixels.size(); ++index) {
        const auto alpha    = static_cast<std::uint32_t>(index & 255);
        sourcePixels[index] = (alpha << 24) | ((alpha / 2) << 16) | (alpha / 3);
    }
    const SkPixmap pixmap(info, sourcePixels.data(), kWidth * sizeof(std::uint32_t));
    const auto     skImage = SkImages::RasterFromPixmapCopy(pixmap);
    if (!skImage) {
        return EXIT_FAILURE;
    }
    Compare(
        "Image source-over",
        image,
        canvas,
        *reference,
        [&] { canvas.DrawImage(source); },
        [&] { sk.drawImage(skImage, 0.0f, 0.0f, SkSamplingOptions()); });

    /*
     * Tiny, unaligned and subpixel rectangles exercise paths that a fullscreen bandwidth
     * benchmark hides. Both renderers use the same operation, color and geometric bounds.
     */
    for (const int extent : {1, 8, 31, 129}) {
        char label[48];
        std::snprintf(label, sizeof(label), "Translucent rect %dx%d", extent, extent);
        Compare(
            label,
            image,
            canvas,
            *reference,
            [&] { canvas.DrawRect(7, 9, extent, extent, drawPaint); },
            [&] { sk.drawRect(SkRect::MakeXYWH(7, 9, extent, extent), paint); },
            4096);
    }
    CompareGradients(image, canvas, *reference);
#if defined(XOS_PICASSO_BENCH_SKIA_PATHOPS)
    ComparePathBoolean(image, canvas, *reference);
#endif
    CompareRecording(image, canvas, *reference);
    CompareEffects(image, canvas, *reference, source, *skImage);
#if defined(XOS_PICASSO_BENCH_SKIA_TEXT)
    if (fontPath) {
        CompareText(fontPath, image, canvas, *reference);
    }
#endif
    if (enforce && belowTarget != 0) {
        std::cerr << belowTarget << " raster workloads below 3x.\n";
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
