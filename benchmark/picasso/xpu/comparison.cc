/**
 * @file comparison.cc
 * @brief Compare synchronized offscreen Metal frames against an optional Graphite build.
 */

#include "../../../components/picasso/xpu/picasso-xpu.h"
#include "../../../components/picasso/effect/image-effects.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <zlib.h>

#if defined(XOS_COMPARE_CAIRO)
#include <cairo/cairo.h>
#endif
#include "skia-device.h"

#include <include/core/SkColorFilter.h>
#include <include/core/SkImage.h>
#include <include/core/SkPaint.h>
#include <include/core/SkPathBuilder.h>
#include <include/core/SkRegion.h>
#include <include/effects/SkImageFilters.h>
#include <include/gpu/graphite/Image.h>

namespace {

using XOS::Picasso::Benchmark::Require;
using Clock = std::chrono::steady_clock;

/**
 * @brief Identical target dimensions in physical pixels for both implementations.
 */
constexpr int kWidth = 1280, kHeight = 720;

/**
 * @brief Count comparison frames with any channel outside the one-byte contract.
 */
unsigned failedFrames = 0;

/**
 * @brief Compare premultiplied channels and report both severe and one-byte differences.
 * @param label Renderer name.
 * @param pixels Completed Picasso frame.
 * @param data Borrowed reference data in native ARGB.
 * @param stride Reference row stride in bytes.
 * @return Count of unequal pixels.
 */
std::size_t ComparePixels(
    const char*                label,
    const XOS::Picasso::Image& pixels,
    const void*                data,
    std::size_t                stride) {
    std::size_t   differences = 0, large = 0, partial = 0;
    std::uint32_t present = 0;
    int           peak    = 0;
    for (int y = 0; y < kHeight; ++y) {
        const auto  row = pixels.Row(y);
        const auto* ref = static_cast<const std::byte*>(data) + y * stride;
        for (int x = 0; x < kWidth; ++x) {
            std::uint32_t value;
            std::memcpy(&value, ref + x * 4, 4);
            present |= value;
            partial += (value >> 24) > 0 && (value >> 24) < 255;
            if (value == row[x]) {
                continue;
            }
            ++differences;
            int delta = 0;
            for (int shift = 0; shift < 32; shift += 8) {
                delta = std::max(
                    delta, std::abs(int((value >> shift) & 255) - int((row[x] >> shift) & 255)));
            }
            peak = std::max(peak, delta);
            large += delta > 16;
        }
    }
    std::printf(
        "%s pixels=%zu/%d over16=%zu peak=%d ref_partial=%zu ",
        label,
        differences,
        kWidth * kHeight,
        large,
        peak,
        partial);
    if (std::string_view(label).starts_with("Skia")) {
        /*
         * A missing Graphite image provider can leave the reference blank.
         * Never accept that missing work as a timing or pixel measurement.
         */
        if (differences && !present) {
            throw std::runtime_error("Empty Skia reference frame");
        }
        failedFrames += peak > 1;
    }
    return differences;
}

/**
 * @brief Own the independent comparison context for this test only.
 */
class Reference : public XOS::Picasso::Benchmark::SkiaDevice {
public:

    /**
     * @brief Start a Metal Graphite recorder with its supported mapping and blend features.
     * @param capture Directory for lossless effect captures, empty to disable export.
     * @throws std::runtime_error On missing hardware or an unusable output directory.
     */
    explicit Reference(const std::filesystem::path& capture)
        : SkiaDevice(kWidth, kHeight), capture_(capture) {
        if (!capture_.empty()) {
            std::filesystem::create_directories(capture_);
        }
    }

    /**
     * @brief Save packed premultiplied BGRA after timing has stopped.
     * @param scene Effect label, null to skip non-effect comparisons.
     * @param renderer Short renderer name used in the capture filename.
     * @param pixels Borrowed top-down native pixels valid through the synchronous write.
     * @param stride Physical bytes between rows, including driver padding.
     * @throws std::runtime_error On file creation, compression or close failure.
     */
    void Capture(const char* scene, const char* renderer, const void* pixels, std::size_t stride)
        const {
        if (capture_.empty() || !scene) {
            return;
        }

        /*
         * Preserve original channel bytes including low-alpha values. A display
         * encoder would need to unpremultiply and could lose those distinctions.
         */
        const auto file   = capture_ / (std::string(scene) + "-" + renderer + ".bgra.gz");
        auto       stream = gzopen(file.c_str(), "wb");
        if (!stream) {
            throw std::runtime_error("Cannot open effect capture");
        }
        bool complete = true;
        for (int y = 0; y < kHeight; ++y) {
            const auto* row = static_cast<const std::byte*>(pixels) + y * stride;
            if (gzwrite(stream, row, kWidth * 4) != kWidth * 4) {
                complete = false;
                break;
            }
        }
        if (gzclose(stream) != Z_OK || !complete) {
            throw std::runtime_error("Incomplete effect capture");
        }
    }

    /**
     * @brief Compare each logical pixel outside the timed interval.
     * @param pixels Completed renderer image.
     * @param scene Optional label for capturing the GPU reference image.
     * @return Number of differing ARGB words.
     * @throws std::runtime_error On readback failure.
     */
    std::size_t Compare(const XOS::Picasso::Image& pixels, const char* scene = nullptr) {
        const auto result = Read();
        Capture(scene, "skia-gpu", result->data(0), result->rowBytes(0));
        return ComparePixels("Skia GPU", pixels, result->data(0), result->rowBytes(0));
    }

private:

    /**
     * @brief Output directory for the four native frame captures per effect.
     */
    std::filesystem::path capture_;
};

/**
 * @brief Time both submission and full GPU completion, excluding downloads.
 * @param renderer Target supporting Flush and Wait.
 * @param draw Recording callable for one frame.
 * @param batch Frames per synchronization point.
 * @return Microseconds through submission and through completion.
 * @throws std::runtime_error On submission failure.
 */
template <class Renderer, class Draw>
std::pair<double, double> Measure(Renderer& renderer, const Draw& draw, int batch) {
    const auto start = Clock::now();

    /*
     * Submissions are individually flushed and share one final synchronization.
     */
    for (int i = 0; i < batch; ++i) {
        draw(i);
        renderer.Flush();
    }
    const auto submitted = Clock::now();
    renderer.Wait();
    const auto completed = Clock::now();
    using Micros         = std::chrono::duration<double, std::micro>;
    return {Micros(submitted - start).count() / batch, Micros(completed - start).count() / batch};
}

/**
 * @brief Report paired median latency for changing opaque or translucent rectangles.
 * @param reference Warm comparison device.
 * @param canvas Warm native device.
 * @param count Number of rectangles.
 * @param alpha Straight source alpha.
 * @param batch Frames per synchronization point.
 * @return Speed ratio for identical frames or zero on differing pixels.
 * @throws std::runtime_error On submission failure.
 */
double CompareFrames(
    Reference&            reference,
    XOS::Picasso::Canvas& canvas,
    int                   count,
    unsigned              alpha,
    int                   batch) {
    /*
     * Prebuild equivalent paint data once for each renderer.
     */
    SkPaint paint;
    paint.setAntiAlias(false);
    XOS::Picasso::Paint solid;
    solid.SetAntialias(false);
    std::vector<double> cpuA, cpuB, fullA, fullB;
    auto&               target = reference.Target();
    for (int frame = 0; frame < 36; ++frame) {
        /*
         * Vary positions between frames, keeping order, coverage and colors identical.
         */
        const auto record = [&](int offset, auto&& draw) {
            for (int i = 0; i < count; ++i) {
                const int  x     = (i * 79 + (frame * batch + offset) * 7) % 1264;
                const int  y     = (i * 53 + (frame * batch + offset) * 3) % 704;
                const auto color = (alpha << 24) | ((i & 1) ? 0x00ff00u : 0xff00ffu);
                draw(x, y, color);
            }
        };
        const auto a = [&]() {
            return Measure(
                canvas,
                [&](int offset) {
                    canvas.Clear(0xff000000);
                    record(offset, [&](int x, int y, unsigned color) {
                        solid.SetColor(color >> 16, color >> 8, color, color >> 24);
                        canvas.DrawRect(x, y, 12, 12, solid);
                    });
                },
                batch);
        };
        const auto b = [&]() {
            return Measure(
                reference,
                [&](int offset) {
                    target.clear(SK_ColorBLACK);
                    record(offset, [&](int x, int y, unsigned color) {
                        paint.setColor(color);
                        target.drawRect(SkRect::MakeXYWH(x, y, 12, 12), paint);
                    });
                },
                batch);
        };

        /*
         * Alternate order and discard eleven warm-up frames.
         */
        const auto first  = frame % 2 ? a() : b();
        const auto second = frame % 2 ? b() : a();
        if (frame >= 11) {
            const auto native = frame % 2 ? first : second;
            const auto other  = frame % 2 ? second : first;
            cpuA.push_back(native.first);
            cpuB.push_back(other.first);
            fullA.push_back(native.second);
            fullB.push_back(other.second);
        }
    }
    for (auto* values : {&cpuA, &cpuB, &fullA, &fullB}) {
        std::sort(values->begin(), values->end());
    }
    const auto differences = reference.Compare(*canvas.Readback());
    std::printf(
        "batch=%d rects=%d alpha=%u differences=%zu submit_us=%.1f/%.1f complete_us=%.1f/%.1f "
        "ratio=%.2fx\n",
        batch,
        count,
        alpha,
        differences,
        cpuA[12],
        cpuB[12],
        fullA[12],
        fullB[12],
        differences ? 0 : fullB[12] / fullA[12]);
    return differences ? 0 : fullB[12] / fullA[12];
}

/**
 * @brief Time repeated two-cubic fills at 800 changing placements on identical targets.
 * @param reference Warm comparison device.
 * @param gpu Picasso Metal target.
 * @param smooth Whether to request edge coverage from each API.
 * @param batch Number of frames per GPU synchronization.
 * @return Lowest measured ratio across the compared targets.
 * @throws std::runtime_error On reference setup or submission failure.
 */
double ComparePaths(Reference& reference, XOS::Picasso::Canvas& gpu, bool smooth, int batch) {
    /*
     * Each API retains the same two cubic segments. White on transparent
     * makes the channel differences directly measure coverage.
     */
    XOS::Picasso::Path path;
    path.MoveTo({2, 13});
    path.CubicTo({2, 0}, {26, 0}, {26, 13});
    path.CubicTo({26, 29}, {2, 29}, {2, 13});
    path.Close();
    XOS::Picasso::Paint paint;
    paint.SetColor(0xffffffff);
    paint.SetAntialias(smooth);
    XOS::Picasso::Image  pixels(kWidth, kHeight);
    XOS::Picasso::Canvas cpu(pixels);
    SkPathBuilder        builder;
    builder.moveTo(2, 13).cubicTo(2, 0, 26, 0, 26, 13).cubicTo(26, 29, 2, 29, 2, 13).close();
    const auto curve = builder.detach();
    SkPaint    ink;
    ink.setColor(SK_ColorWHITE);
    ink.setAntiAlias(smooth);
    const auto surface = SkSurfaces::Raster(
        SkImageInfo::Make(kWidth, kHeight, kBGRA_8888_SkColorType, kPremul_SkAlphaType));
    Require(bool(surface));
#if defined(XOS_COMPARE_CAIRO)
    /*
     * Retain a Cairo path outside the measured loop as well.
     */
    std::unique_ptr<cairo_surface_t, decltype(&cairo_surface_destroy)> raster(
        cairo_image_surface_create(CAIRO_FORMAT_ARGB32, kWidth, kHeight), cairo_surface_destroy);
    std::unique_ptr<cairo_t, decltype(&cairo_destroy)> context(
        cairo_create(raster.get()), cairo_destroy);
    auto* cr = context.get();
    cairo_set_antialias(cr, smooth ? CAIRO_ANTIALIAS_GRAY : CAIRO_ANTIALIAS_NONE);
    cairo_move_to(cr, 2, 13);
    cairo_curve_to(cr, 2, 0, 26, 0, 26, 13);
    cairo_curve_to(cr, 26, 29, 2, 29, 2, 13);
    cairo_close_path(cr);
    std::unique_ptr<cairo_path_t, decltype(&cairo_path_destroy)> retained(
        cairo_copy_path(cr), cairo_path_destroy);
    cairo_new_path(cr);
    cairo_set_source_rgba(cr, 1, 1, 1, 1);
    constexpr int kTargets = 5;
#else
    constexpr int kTargets = 4;
#endif

    /*
     * Rotate the execution order and retain the median of 25 complete frames.
     * The two GPU measurements include submission and a wait, excluding readback.
     */
    std::array<std::vector<double>, kTargets> timings;
    for (int frame = 0; frame < 35; ++frame) {
        const auto repeat = [&](int phase, auto draw) {
            for (int i = 0; i < 800; ++i) {
                draw((i % 40) * 32 + (phase + i) % 5 + 1, (i / 40) * 36 + (phase + i) % 7 + 1);
            }
        };
        for (int step = 0; step < kTargets; ++step) {
            const int  id     = (step + frame) % kTargets;
            const auto start  = Clock::now();
            const int  frames = (id == 2 || id == 3) ? batch : 1;
            for (int n = 0; n < frames; ++n) {
                const int phase = frame * batch + batch - frames + n;
                if (id == 0 || id == 2) {
                    auto& canvas = id == 0 ? cpu : gpu;
                    canvas.Clear();
                    repeat(phase, [&](int x, int y) {
                        canvas.Draw(path, {double(x), double(y)}, paint);
                    });
                    canvas.Flush();
                } else if (id == 1 || id == 3) {
                    auto& canvas = id == 1 ? *surface->getCanvas() : reference.Target();
                    canvas.clear(SK_ColorTRANSPARENT);
                    repeat(phase, [&](int x, int y) {
                        canvas.setMatrix(SkMatrix::Translate(x, y));
                        canvas.drawPath(curve, ink);
                    });
                    canvas.resetMatrix();
                    if (id == 3) {
                        reference.Flush();
                    }
                }
#if defined(XOS_COMPARE_CAIRO)
                else {
                    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
                    cairo_paint(cr);
                    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
                    repeat(phase, [&](int x, int y) {
                        cairo_identity_matrix(cr);
                        cairo_translate(cr, x, y);
                        cairo_append_path(cr, retained.get());
                        cairo_fill(cr);
                    });
                    cairo_surface_flush(raster.get());
                    Require(cairo_status(cr) == CAIRO_STATUS_SUCCESS);
                }
#endif
            }
            if (id == 2) {
                gpu.Wait();
            } else if (id == 3) {
                reference.Wait();
            }
            const auto elapsed =
                std::chrono::duration<double, std::micro>(Clock::now() - start).count() / frames;
            if (frame >= 10) {
                timings[id].push_back(elapsed);
            }
        }
    }
    for (auto& values : timings) {
        std::sort(values.begin(), values.end());
    }

    /*
     * Compare the last identical placement sequence outside the timing region.
     */
    double worst = timings[3][12] / timings[2][12];
    if (batch == 1) {
        worst = std::min(worst, timings[1][12] / timings[0][12]);
        SkPixmap map;
        Require(surface->peekPixels(&map));
        std::printf("paths=800 aa=%d ", smooth);
        ComparePixels("Skia CPU", pixels, map.addr(), map.rowBytes());
        std::printf(
            "cpu_us=%.1f/%.1f ratio=%.2fx\n",
            timings[0][12],
            timings[1][12],
            timings[1][12] / timings[0][12]);
#if defined(XOS_COMPARE_CAIRO)
        std::printf("paths=800 aa=%d ", smooth);
        worst = std::min(worst, timings[4][12] / timings[0][12]);
        ComparePixels(
            "Cairo CPU",
            pixels,
            cairo_image_surface_get_data(raster.get()),
            cairo_image_surface_get_stride(raster.get()));
        std::printf(
            "cpu_us=%.1f/%.1f ratio=%.2fx\n",
            timings[0][12],
            timings[4][12],
            timings[4][12] / timings[0][12]);
#endif
    }
    std::printf("batch=%d paths=800 aa=%d ", batch, smooth);
    reference.Compare(*gpu.Readback());
    std::printf(
        "gpu_us=%.1f/%.1f ratio=%.2fx\n",
        timings[2][12],
        timings[3][12],
        timings[3][12] / timings[2][12]);
    return worst;
}

/**
 * @brief Compare identical prepared region draws including clear and synchronized submission.
 * @param reference Reference GPU target.
 * @param gpu Picasso GPU target.
 * @param step Cell spacing in pixels.
 * @param alpha Source opacity over transparent black.
 * @param alternate Switch between two prepared regions to force geometry rebuilds.
 * @return Smaller of the two same-device speed ratios.
 * @throws std::runtime_error On setup, submission or pixel mismatch.
 */
double CompareRegions(
    Reference&            reference,
    XOS::Picasso::Canvas& gpu,
    int                   step,
    unsigned              alpha,
    bool                  alternate) {
    using namespace XOS::Picasso;
    std::vector<PixelRect> cells;
    std::vector<SkIRect>   rectangles;
    for (int y = 0; y + step <= kHeight; y += step) {
        for (int x = 0; x + step <= kWidth; x += step) {
            const int left = x + (y / step) % 2;
            cells.push_back({left, y, left + step / 2, y + step / 2});
            rectangles.push_back(SkIRect::MakeXYWH(left, y, step / 2, step / 2));
        }
    }
    const Region region(cells);
    SkRegion     other;
    Require(other.setRects(rectangles.data(), static_cast<int>(rectangles.size())));
    const auto shifted = region.Translated(1, 1);
    SkRegion   translated;
    other.translate(1, 1, &translated);
    Image      pixels(kWidth, kHeight);
    Canvas     cpu(pixels);
    const auto surface = SkSurfaces::Raster(
        SkImageInfo::Make(kWidth, kHeight, kBGRA_8888_SkColorType, kPremul_SkAlphaType));
    Require(bool(surface));
    Paint paint;
    paint.SetColor(255, 255, 255, alpha);
    SkPaint ink;
    ink.setARGB(alpha, 255, 255, 255);
    std::array<std::vector<double>, 4> samples;
    for (int frame = 0; frame < 30; ++frame) {
        for (int phase = 0; phase < 4; ++phase) {
            const int  id    = (phase + frame) % 4;
            const auto start = Clock::now();
            if (id == 0 || id == 2) {
                auto& canvas = id == 0 ? cpu : gpu;
                canvas.Clear();
                canvas.DrawRegion(alternate && frame % 2 ? shifted : region, paint);
                if (id == 2) {
                    canvas.Wait();
                }
            } else {
                auto& canvas = id == 1 ? *surface->getCanvas() : reference.Target();
                canvas.clear(SK_ColorTRANSPARENT);
                canvas.drawRegion(alternate && frame % 2 ? translated : other, ink);
                if (id == 3) {
                    reference.Flush();
                    reference.Wait();
                }
            }
            const double elapsed =
                std::chrono::duration<double, std::micro>(Clock::now() - start).count();
            if (frame >= 5) {
                samples[id].push_back(elapsed);
            }
        }
    }
    for (auto& times : samples) {
        std::sort(times.begin(), times.end());
    }
    SkPixmap map;
    Require(surface->peekPixels(&map));
    std::printf("regions=%zu alpha=%u alternate=%d ", region.Rectangles().size(), alpha, alternate);
    const auto   cpuErrors = ComparePixels("Skia CPU", pixels, map.addr(), map.rowBytes());
    const auto   gpuErrors = reference.Compare(*gpu.Readback());
    const double cpuRatio  = samples[1][12] / samples[0][12],
                 gpuRatio  = samples[3][12] / samples[2][12];
    std::printf(
        "cpu_us=%.2f/%.2f ratio=%.3fx gpu_us=%.2f/%.2f ratio=%.3fx\n",
        samples[0][12],
        samples[1][12],
        cpuRatio,
        samples[2][12],
        samples[3][12],
        gpuRatio);
    if (cpuErrors || gpuErrors) {
        throw std::runtime_error("Region pixel mismatch");
    }
    return std::min(cpuRatio, gpuRatio);
}

/**
 * @brief Draw one deterministic moving group on both implementations.
 * @param canvas Target canvas or unfiltered image fixture with initialized background.
 * @param frame Frame number changing the input pixels between measurements.
 * @param varying Move primitives independently and vary colors on every frame.
 * @details The same integer bounds and opaque colors isolate filter error from edge sampling.
 */
template <class Target>
void DrawEffectInput(Target& canvas, int frame, bool varying) {
    /*
     * Mix multiple edge orientations, narrow isolated shapes and overlapping colors.
     */
    constexpr unsigned kColors[] = {0xff197ac4, 0xfff14a25, 0xff32ad6c, 0xffd29341};
    for (int index = 0; index < 48; ++index) {
        const int  phase = varying ? frame * (index % 9 + 1) : frame;
        const int  x     = 46 + (index * 143 + phase * 3) % 1060;
        const int  y     = 43 + (index * 83 + phase) % 524;
        const int  width = index % 5 == 0 ? 3 : 107;
        const auto color = kColors[(index + (varying ? frame : 0)) % 4];
        if constexpr (std::is_same_v<Target, SkCanvas>) {
            SkPaint ink;
            ink.setColor(color);
            canvas.drawRect(SkRect::MakeXYWH(x, y, width, 74), ink);
        } else if constexpr (std::is_same_v<Target, XOS::Picasso::Image>) {
            /*
             * All fixture rectangles are opaque and inside the image.
             * Assign identical raw input bytes before timing either API.
             */
            for (int row = y; row < y + 74; ++row) {
                std::fill_n(canvas.Row(row).begin() + x, width, color);
            }
        } else {
            XOS::Picasso::Paint ink;
            ink.SetColor(color);
            canvas.DrawRect(x, y, width, 74, ink);
        }
    }
}

/**
 * @brief Measure successive dynamic Metal layers without interleaved CPU filter work.
 * @param batch Number of consecutive frames before each completion wait.
 * @details Include submission and completion in each sample. The final image of each
 * sequence must match a separately rendered CPU frame before its timing is accepted.
 * @throws std::runtime_error On a failed restore, missing device or mismatched pixel.
 */
void ProfileBlur(int batch) {
    using namespace XOS::Picasso;
    constexpr int kWarmup = 6, kSamples = 31;
    Canvas        gpu(kWidth, kHeight, Xpu::Backend::METAL);
    Image         pixels(kWidth, kHeight);
    Canvas        cpu(pixels);
    for (int sigma : {0, 1, 4, 12, 24, 43}) {
        for (unsigned axes : {1u, 2u, 3u, 4u}) {
            if (!sigma && axes != 3) {
                continue;
            }
            const bool         backdrop = axes == 4;
            const GaussianBlur blur(
                backdrop || (axes & 1) ? sigma : 0,
                backdrop || (axes & 2) ? sigma : 0,
                BlurQuality::FAST,
                backdrop ? BlurEdge::CLAMP : BlurEdge::TRANSPARENT);
            Paint group;
            if (backdrop) {
                group.SetBackgroundBlur(&blur);
            } else if (sigma) {
                group.SetContentBlur(&blur);
            }
            /**
             * @brief Replay identical moving rectangles and colors on either canvas.
             * @param canvas CPU reference or Metal target.
             * @param frame Absolute frame number including warmup submissions.
             */
            const auto draw = [&](Canvas& canvas, int frame) {
                canvas.Clear();
                if (backdrop) {
                    DrawEffectInput(canvas, frame, true);
                }
                canvas.SaveLayer(group);
                if (!backdrop) {
                    DrawEffectInput(canvas, frame, true);
                }
                Require(canvas.Restore());
            };
            std::array<double, kSamples> timings{};
            for (int frame = 0; frame < kWarmup + kSamples; ++frame) {
                const auto start = Clock::now();
                for (int offset = 0; offset < batch; ++offset) {
                    draw(gpu, frame * batch + offset);
                }
                gpu.Wait();
                if (frame >= kWarmup) {
                    timings[frame - kWarmup] =
                        std::chrono::duration<double, std::micro>(Clock::now() - start).count() /
                        batch;
                }
            }
            std::ranges::sort(timings);
            draw(cpu, (kWarmup + kSamples) * batch - 1);
            const auto actual = gpu.Readback();
            std::printf("sigma=%d axes=%u batch=%d ", sigma, axes, batch);
            Require(!ComparePixels(
                "CPU-Metal", *actual, pixels.Pixels().data(), pixels.StridePixels() * 4));
            std::printf(
                "median_us=%.2f p95_us=%.2f\n",
                timings[kSamples / 2],
                timings[kSamples * 95 / 100]);
        }
    }
}

/**
 * @brief Time fresh filtered layers on Picasso and Skia using synchronized frame boundaries.
 * @param reference Graphite GPU target and queue.
 * @param gpu Picasso Metal target on the same adapter.
 * @param varying Change the source contents independently of translation.
 * @param label Effect name for pixel and time diagnostics.
 * @param sigma Gaussian standard deviation in pixels, zero for a color-only operation.
 * @param backdrop Filter existing parent pixels before drawing the group.
 * @param color Optional Picasso color operation borrowed through setup.
 * @param matrix Matching Skia matrix, null unless color is supplied.
 * @param shadow Optional image shadow offset in source pixels, identical for both APIs.
 * @return Smaller of the CPU and GPU median speed ratios.
 * @throws std::runtime_error On setup, synchronization or layer restoration failure.
 */
double CompareEffect(
    Reference&                         reference,
    XOS::Picasso::Canvas&              gpu,
    bool                               varying,
    const char*                        label,
    float                              sigma,
    bool                               backdrop = false,
    const XOS::Picasso::ColorFilter*   color    = nullptr,
    const float*                       matrix   = nullptr,
    std::optional<XOS::Picasso::Point> shadow   = std::nullopt) {
    using namespace XOS::Picasso;
    Image      pixels(kWidth, kHeight);
    Canvas     cpu(pixels);
    const auto surface = SkSurfaces::Raster(
        SkImageInfo::Make(kWidth, kHeight, kBGRA_8888_SkColorType, kPremul_SkAlphaType));
    Require(bool(surface));

    const GaussianBlur blur(
        sigma, BlurQuality::FAST, backdrop ? BlurEdge::CLAMP : BlurEdge::TRANSPARENT);
    Paint                group;
    Paint                shadowPaint;
    SkPaint              other;
    sk_sp<SkImageFilter> background;
    if (shadow) {
        ImageEffects sequence;
        sequence.Add(DropShadow(*shadow, sigma, 0x80000000));
        shadowPaint.SetImageEffects(&sequence);
        other.setImageFilter(SkImageFilters::DropShadow(
            float(shadow->x_), float(shadow->y_), sigma, sigma, 0x80000000u, nullptr));
    } else if (backdrop) {
        group.SetBackgroundBlur(&blur);
        background = SkImageFilters::Blur(sigma, sigma, SkTileMode::kClamp, nullptr);
    } else if (sigma > 0) {
        group.SetContentBlur(&blur);
        other.setImageFilter(SkImageFilters::Blur(sigma, sigma, SkTileMode::kDecal, nullptr));
    }
    if (color) {
        group.SetLayerColorFilter(color);
        other.setColorFilter(SkColorFilters::Matrix(matrix));
    }

    /*
     * Rotate execution order. Exclude three warm-up frames, include actual queue
     * completion and perform all readbacks after the final measured frame.
     */
    std::array<std::vector<double>, 4> samples;
    for (int frame = 0; frame < 14; ++frame) {
        /*
         * Both renderers receive a fresh unfiltered image. Time the upload,
         * device filter, composition and completion without CPU preparation.
         */
        std::optional<Image> input;
        sk_sp<SkImage>       referenceImage;
        if (shadow) {
            input.emplace(kWidth, kHeight);
            std::ranges::fill(input->Pixels(), 0u);
            DrawEffectInput(*input, frame, varying);
            const SkPixmap source(surface->imageInfo(), input->Pixels().data(), input->RowBytes());
            referenceImage = SkImages::RasterFromPixmapCopy(source);
            Require(bool(referenceImage));
        }
        for (int phase = 0; phase < 4; ++phase) {
            const int  id    = (phase + frame) % 4;
            const auto start = Clock::now();
            if (id == 0 || id == 2) {
                auto& canvas = id == 0 ? cpu : gpu;
                canvas.Clear(backdrop ? 0xff203040 : 0);
                if (shadow) {
                    canvas.DrawImage(*input, {}, shadowPaint);
                } else {
                    if (backdrop) {
                        DrawEffectInput(canvas, frame, varying);
                    }
                    canvas.SaveLayer(group);
                    if (!backdrop) {
                        DrawEffectInput(canvas, frame, varying);
                    }
                    Require(canvas.Restore());
                }
                if (id == 2) {
                    canvas.Wait();
                }
            } else {
                auto& canvas = id == 1 ? *surface->getCanvas() : reference.Target();
                canvas.clear(backdrop ? 0xff203040 : 0);
                if (shadow) {
                    /*
                     * The Graphite recorder has no implicit image provider.
                     * Include its explicit texture upload in the device timer.
                     */
                    auto source = id == 3
                                      ? SkImages::TextureFromImage(
                                            reference.Surface().recorder(), referenceImage.get())
                                      : referenceImage;
                    Require(bool(source));
                    canvas.drawImage(source.get(), 0, 0, SkSamplingOptions(), &other);
                } else {
                    if (backdrop) {
                        DrawEffectInput(canvas, frame, varying);
                    }
                    canvas.saveLayer(SkCanvas::SaveLayerRec(nullptr, &other, background.get(), 0));
                    if (!backdrop) {
                        DrawEffectInput(canvas, frame, varying);
                    }
                    canvas.restore();
                }
                if (id == 3) {
                    reference.Flush();
                    reference.Wait();
                }
            }
            const double elapsed =
                std::chrono::duration<double, std::micro>(Clock::now() - start).count();
            if (frame >= 3) {
                samples[id].push_back(elapsed);
            }
        }
    }
    for (auto& times : samples) {
        std::sort(times.begin(), times.end());
    }

    /*
     * Compare the same output frame across devices as well as against both Skia targets.
     */
    SkPixmap map;
    Require(surface->peekPixels(&map));
    const auto actual = gpu.Readback();
    std::printf("effect=%s ", label);
    const auto parity    = ComparePixels("CPU-Metal", *actual, pixels.Pixels().data(), kWidth * 4);
    const auto cpuErrors = ComparePixels("Skia CPU", pixels, map.addr(), map.rowBytes());
    const auto gpuErrors = reference.Compare(*actual, label);
    reference.Capture(label, "picasso-cpu", pixels.Pixels().data(), pixels.StridePixels() * 4);
    reference.Capture(label, "picasso-metal", actual->Pixels().data(), actual->StridePixels() * 4);
    reference.Capture(label, "skia-cpu", map.addr(), map.rowBytes());
    const double cpuRatio = samples[1][5] / samples[0][5];
    const double gpuRatio = samples[3][5] / samples[2][5];
    std::printf(
        "cpu_us=%.2f/%.2f ratio=%.3fx gpu_us=%.2f/%.2f ratio=%.3fx\n",
        samples[0][5],
        samples[1][5],
        cpuRatio,
        samples[2][5],
        samples[3][5],
        gpuRatio);
    if (parity) {
        throw std::runtime_error("Picasso effect mismatch between CPU and Metal");
    }

    /*
     * The color-only inputs are opaque and use exactly representable coefficients.
     * Different Gaussian support and rounding are reported separately above.
     */
    if (sigma == 0 && color && (cpuErrors || gpuErrors)) {
        throw std::runtime_error("Skia color effect mismatch");
    }
    return std::min(cpuRatio, gpuRatio);
}

/**
 * @brief Sweep both Gaussian algorithms and the supported layer color transforms.
 * @param reference Graphite surface on the same adapter.
 * @param canvas Metal drawing target.
 * @param varying Change primitive positions and colors independently on each frame.
 * @return Minimum synchronized CPU or GPU speed ratio across the sweep.
 * @throws std::runtime_error On a device error or differing Picasso pixels.
 */
double CompareEffects(Reference& reference, XOS::Picasso::Canvas& canvas, bool varying) {
    using XOS::Picasso::ColorFilter;
    const auto        gray       = ColorFilter::Grayscale();
    const auto        invert     = ColorFilter::Invert();
    const auto        saturation = ColorFilter::Saturation(0.5);
    const ColorFilter swap({0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0});

    /*
     * Coefficients match Picasso's fixed-point luminance weights exactly.
     */
    constexpr float r = 54.f / 256, g = 183.f / 256, b = 19.f / 256;
    constexpr float kGray[]{r, g, b, 0, 0, r, g, b, 0, 0, r, g, b, 0, 0, 0, 0, 0, 1, 0};
    constexpr float kInvert[]{-1, 0, 0, 0, 1, 0, -1, 0, 0, 1, 0, 0, -1, 0, 1, 0, 0, 0, 1, 0};
    constexpr float kSaturation[]{
        0.5f + r / 2,
        g / 2,
        b / 2,
        0,
        0,
        r / 2,
        0.5f + g / 2,
        b / 2,
        0,
        0,
        r / 2,
        g / 2,
        0.5f + b / 2,
        0,
        0,
        0,
        0,
        0,
        1,
        0};
    constexpr float kSwap[]{0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0};
    return std::min(
        {CompareEffect(reference, canvas, varying, "blur-1", 1),
         CompareEffect(reference, canvas, varying, "blur-2", 2),
         CompareEffect(reference, canvas, varying, "blur-4", 4),
         CompareEffect(reference, canvas, varying, "blur-12", 12),
         CompareEffect(reference, canvas, varying, "blur-24", 24),
         CompareEffect(reference, canvas, varying, "backdrop-4", 4, true),
         CompareEffect(reference, canvas, varying, "grayscale", 0, false, &gray, kGray),
         CompareEffect(reference, canvas, varying, "invert", 0, false, &invert, kInvert),
         CompareEffect(
             reference, canvas, varying, "saturation", 0, false, &saturation, kSaturation),
         CompareEffect(reference, canvas, varying, "matrix", 0, false, &swap, kSwap),
         CompareEffect(reference, canvas, varying, "blur-invert", 4, false, &invert, kInvert),
         CompareEffect(
             reference,
             canvas,
             varying,
             "shadow-fractional",
             4,
             false,
             nullptr,
             nullptr,
             XOS::Picasso::Point{7.5, 5.25}),
         CompareEffect(
             reference,
             canvas,
             varying,
             "shadow-integer",
             4,
             false,
             nullptr,
             nullptr,
             XOS::Picasso::Point{7, 5})});
}

}

/**
 * @brief Compare the selected effects or regions, or run the combined rendering suite.
 * @param argc Argument count including the executable.
 * @param argv Select --effects, --vary-effects, --capture-effects DIR or --regions and optionally
 * --require-3x or --require-pixels. Use --profile-blur or --profile-blur-batch to measure
 * individual axes.
 * @return Nonzero on setup failure, a required pixel mismatch or a missed speed target.
 */
int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::strcmp(argv[1], "--profile-blur") == 0) {
            ProfileBlur(1);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--profile-blur-batch") == 0) {
            ProfileBlur(8);
            return 0;
        }
        std::filesystem::path capture;
        bool                  requirePixels = false;
        bool                  enforce = false, regions = false, effects = false, varying = false;
        for (int i = 1; i < argc; ++i) {
            if (std::strcmp(argv[i], "--require-3x") == 0) {
                enforce       = true;
                requirePixels = true;
            } else if (std::strcmp(argv[i], "--require-pixels") == 0) {
                requirePixels = true;
            } else if (
                std::strcmp(argv[i], "--capture-effects") == 0 && !regions && i + 1 < argc &&
                argv[i + 1][0] != '-' && argv[i + 1][0]) {
                capture = argv[++i];
                effects = true;
            } else if (std::strcmp(argv[i], "--vary-effects") == 0 && !regions) {
                effects = true;
                varying = true;
            } else if (std::strcmp(argv[i], "--effects") == 0 && !regions) {
                effects = true;
            } else if (std::strcmp(argv[i], "--regions") == 0 && !effects) {
                regions = true;
            } else {
                throw std::invalid_argument(
                    "Expected --regions, --effects, --vary-effects or --capture-effects DIR and "
                    "optional "
                    "--require-3x or --require-pixels");
            }
        }
        double               worst = std::numeric_limits<double>::infinity();
        Reference            reference(capture);
        XOS::Picasso::Canvas canvas(kWidth, kHeight, XOS::Picasso::Xpu::Backend::METAL);
        if (!regions) {
            worst = CompareEffects(reference, canvas, varying);
        }
        if (effects) {
            std::fprintf(stdout, "skia_frames_over_one=%u\n", failedFrames);
            std::printf("minimum_ratio=%.2fx target_3x=%s\n", worst, worst >= 3 ? "pass" : "fail");
            return (requirePixels && failedFrames) || (enforce && worst < 3) ? 1 : 0;
        }
        for (int step : {32, 8}) {
            for (unsigned alpha : {255u, 128u}) {
                for (bool alternate : {false, true}) {
                    worst =
                        std::min(worst, CompareRegions(reference, canvas, step, alpha, alternate));
                }
            }
        }
        if (regions) {
            std::fprintf(stdout, "skia_frames_over_one=%u\n", failedFrames);
            std::printf("minimum_ratio=%.2fx target_3x=%s\n", worst, worst >= 3 ? "pass" : "fail");
            return (requirePixels && failedFrames) || (enforce && worst < 3) ? 1 : 0;
        }
        for (int batch : {1, 8}) {
            worst = std::min(worst, ComparePaths(reference, canvas, false, batch));
            worst = std::min(worst, ComparePaths(reference, canvas, true, batch));
        }
        for (int count : {1000, 20000}) {
            for (unsigned alpha : {255u, 128u}) {
                for (int batch : {1, 8}) {
                    worst = std::min(worst, CompareFrames(reference, canvas, count, alpha, batch));
                }
            }
        }
        std::fprintf(stdout, "skia_frames_over_one=%u\n", failedFrames);
        std::printf("minimum_ratio=%.2fx target_3x=%s\n", worst, worst >= 3 ? "pass" : "fail");
        return (!requirePixels || !failedFrames) && worst > 0 && (!enforce || worst >= 3) ? 0 : 1;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
