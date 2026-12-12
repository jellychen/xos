/**
 * @file comparison.cc
 * @brief Compare synchronized offscreen Metal frames against an optional Graphite build.
 */

#include "../../../components/picasso/xpu/picasso-xpu.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <limits>

#if defined(XOS_COMPARE_CAIRO)
#include <cairo/cairo.h>
#endif
#include <dawn/dawn_proc.h>
#include <dawn/native/DawnNative.h>
#include <include/core/SkCanvas.h>
#include <include/core/SkPaint.h>
#include <include/core/SkPathBuilder.h>
#include <include/core/SkSurface.h>
#include <include/gpu/graphite/Context.h>
#include <include/gpu/graphite/ContextOptions.h>
#include <include/gpu/graphite/Recorder.h>
#include <include/gpu/graphite/Recording.h>
#include <include/gpu/graphite/Surface.h>
#include <include/gpu/graphite/dawn/DawnBackendContext.h>

namespace {

namespace Graphite = skgpu::graphite;
using Clock        = std::chrono::steady_clock;

/**
 * @brief Identical target dimensions in physical pixels for both implementations.
 */
constexpr int kWidth = 1280, kHeight = 720;

/**
 * @brief Use production GPU checks in optimized benchmarks.
 * @param condition Expected invariant.
 * @throws std::runtime_error On a failed setup or submission.
 */
void Require(bool condition) {
    if (!condition) {
        throw std::runtime_error("Graphite setup, submission or readback failed");
    }
}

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
    std::size_t differences = 0, large = 0, partial = 0;
    int         peak = 0;
    for (int y = 0; y < kHeight; ++y) {
        const auto  row = pixels.Row(y);
        const auto* ref = static_cast<const std::byte*>(data) + y * stride;
        for (int x = 0; x < kWidth; ++x) {
            std::uint32_t value;
            std::memcpy(&value, ref + x * 4, 4);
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
    return differences;
}

/**
 * @brief Own the independent comparison context for this test only.
 */
class Reference {
public:

    /**
     * @brief Start a Metal Graphite recorder with its supported mapping and blend features.
     * @throws std::runtime_error On missing hardware.
     */
    Reference() {
        /*
         * Use the native dispatch only in this benchmark executable.
         */
        const auto procs = dawn::native::GetProcs();
        dawnProcSetProcs(&procs);
        constexpr auto           kWait = wgpu::InstanceFeatureName::TimedWaitAny;
        wgpu::InstanceDescriptor instance;
        instance.requiredFeatureCount = 1;
        instance.requiredFeatures     = &kWait;
        native_                       = std::make_unique<dawn::native::Instance>(&instance);

        /*
         * Graphite uses native buffer mapping and optional dual-source blending.
         */
        constexpr const char*       kToggles[] = {"allow_unsafe_apis"};
        wgpu::DawnTogglesDescriptor toggle;
        toggle.enabledToggleCount = 1;
        toggle.enabledToggles     = kToggles;
        wgpu::RequestAdapterOptions request;
        request.backendType = wgpu::BackendType::Metal;
        request.nextInChain = &toggle;
        const auto adapters = native_->EnumerateAdapters(&request);
        Require(!adapters.empty());
        wgpu::Adapter                  adapter(adapters.front().Get());
        std::vector<wgpu::FeatureName> features;
        using Feature = wgpu::FeatureName;
        for (auto feature :
             {Feature::MSAARenderToSingleSampled,
              Feature::TransientAttachments,
              Feature::DualSourceBlending,
              Feature::BufferMapExtendedUsages,
              Feature::DawnLoadResolveTexture,
              Feature::DawnPartialLoadResolveTexture,
              Feature::R8UnormStorage}) {
            if (adapter.HasFeature(feature)) {
                features.push_back(feature);
            }
        }
        wgpu::DeviceDescriptor device;
        device.nextInChain          = &toggle;
        device.requiredFeatures     = features.data();
        device.requiredFeatureCount = features.size();
        Graphite::DawnBackendContext backend;
        backend.fInstance = wgpu::Instance(native_->Get());
        backend.fDevice   = adapter.CreateDevice(&device);
        Require(bool(backend.fDevice));
        backend.fQueue = backend.fDevice.GetQueue();
        context_       = Graphite::ContextFactory::MakeDawn(backend, {});
        Require(bool(context_));
        recorder_ = context_->makeRecorder();
        Require(bool(recorder_));
        surface_ =
            SkSurfaces::RenderTarget(recorder_.get(), SkImageInfo::MakeN32Premul(kWidth, kHeight));
        Require(bool(surface_));
    }

    /**
     * @brief Borrow the comparison canvas.
     * @return Recorder-bound surface canvas.
     */
    SkCanvas& Target() {
        return *surface_->getCanvas();
    }

    /**
     * @brief Submit a recording without waiting for queue completion.
     * @throws std::runtime_error On driver failure.
     */
    void Flush() {
        auto                          recording = recorder_->snap();
        Graphite::InsertRecordingInfo info;
        info.fRecording = recording.get();
        Require(recording && context_->insertRecording(info) && context_->submit());
    }

    /**
     * @brief Wait for previously submitted commands.
     * @throws std::runtime_error On driver failure.
     */
    void Wait() {
        Graphite::SubmitInfo info;
        info.fSync = Graphite::SyncToCpu::kYes;
        Require(context_->submit(info));
    }

    /**
     * @brief Compare each logical pixel outside the timed interval.
     * @param pixels Completed renderer image.
     * @return Number of differing ARGB words.
     * @throws std::runtime_error On readback failure.
     */
    std::size_t Compare(const XOS::Picasso::Image& pixels) {
        /*
         * The callback owns its result until the synchronized comparison finishes.
         */
        using Result = std::unique_ptr<const SkImage::AsyncReadResult>;
        Result result;
        context_->asyncRescaleAndReadPixels(
            surface_.get(),
            surface_->imageInfo(),
            SkIRect::MakeWH(kWidth, kHeight),
            SkImage::RescaleGamma::kSrc,
            SkImage::RescaleMode::kNearest,
            [](void* destination, Result source) {
                *static_cast<Result*>(destination) = std::move(source);
            },
            &result);
        Wait();
        Require(bool(result));
        return ComparePixels("Skia GPU", pixels, result->data(0), result->rowBytes(0));
    }

private:

    /**
     * @brief Instance, context, recorder and surface in dependency order.
     */
    std::unique_ptr<dawn::native::Instance> native_;
    std::unique_ptr<Graphite::Context>      context_;
    std::unique_ptr<Graphite::Recorder>     recorder_;
    sk_sp<SkSurface>                        surface_;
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
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(kWidth, kHeight));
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

}

/**
 * @brief Run two batch sizes and both blend workloads.
 * @param argc Argument count including the executable.
 * @param argv Optional --require-3x to enforce every reported timing threshold.
 * @return Nonzero on setup failure, a rectangle mismatch or a requested speed gate failure.
 */
int main(int argc, char** argv) {
    try {
        const bool enforce = argc == 2 && std::strcmp(argv[1], "--require-3x") == 0;
        if (argc != 1 && !enforce) {
            throw std::invalid_argument("Expected --require-3x or no arguments");
        }
        double               worst = std::numeric_limits<double>::infinity();
        Reference            reference;
        XOS::Picasso::Canvas canvas(kWidth, kHeight, XOS::Picasso::Xpu::Backend::METAL);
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
        std::printf("minimum_ratio=%.2fx target_3x=%s\n", worst, worst >= 3 ? "pass" : "fail");
        return worst > 0 && (!enforce || worst >= 3) ? 0 : 1;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
