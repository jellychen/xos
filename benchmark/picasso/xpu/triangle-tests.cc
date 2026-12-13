/**
 * @file triangle-tests.cc
 * @brief Differential checks against the original m144 Ganesh vertex writers.
 */

#include "triangle-fixture.h"
#include "../reference-path.h"
#include "../../../components/picasso/geometry/stroke.h"
#include "../../../components/picasso/xpu/backend/device.h"
#include "../../../components/picasso/xpu/core/renderer.h"
#include "../../../components/picasso/xpu/core/feather.h"

#include "src/gpu/ganesh/GrEagerVertexAllocator.h"
#include "src/gpu/ganesh/geometry/GrAATriangulator.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string_view>
#include <vector>

namespace {

using namespace XOS::Picasso;

/**
 * @brief Capture exactly the prefix initialized by the reference triangulator.
 */
class Capture final : public GrEagerVertexAllocator {
public:

    /**
     * @brief Interleaved reference coordinates and optional normalized coverage.
     */
    std::vector<float> values_;

    /**
     * @brief Number of floats per reference vertex.
     */
    std::size_t stride_ = 0;

    /**
     * @brief Reserve the requested upper bound before winding rejection.
     * @param stride Bytes per vertex.
     * @param count Maximum vertex count.
     * @return Writable contiguous storage.
     * @throws std::bad_alloc When allocation fails.
     */
    void* lock(std::size_t stride, int count) override {
        stride_ = stride / sizeof(float);
        values_.resize(stride_ * count);
        return values_.data();
    }

    /**
     * @brief Discard unused capacity from the comparison.
     * @param count Number of vertices actually written.
     */
    void unlock(int count) override {
        values_.resize(count * stride_);
    }
};

/**
 * @brief Rasterize each vertex source with identical clipping, interpolation and blending.
 * @param device Shared offscreen target of 128 by 128 pixels.
 * @param reference Ordered floating point vertices from Ganesh.
 * @param triangles Native triangles in untransformed device coordinates.
 * @return True when every resolved ARGB pixel matches.
 * @throws std::bad_alloc On staging allocation failure.
 * @throws std::runtime_error On device submission or readback failure.
 */
bool ComparePixels(
    Xpu::Detail::Device&                   device,
    const Capture&                         reference,
    std::span<const Xpu::Detail::Instance> triangles) {
    Image                              expected(128, 128), actual(128, 128);
    std::vector<Xpu::Detail::Instance> upload;
    const Xpu::Detail::TriangleStream  stream{
        upload, 1. / 64, -1. / 64, 0xffffffff, reference.stride_ == 2 ? device.CenterBias() : 0};
    for (std::size_t i = 0; i < reference.values_.size();) {
        Point    corners[3];
        unsigned coverage = 0;
        for (unsigned j = 0; j < 3; ++j) {
            corners[j]       = {reference.values_[i], reference.values_[i + 1]};
            const auto alpha = reference.stride_ == 2
                                   ? 255u
                                   : unsigned(std::lround(reference.values_[i + 2] * 255));
            coverage |= alpha << (8 * j);
            i += reference.stride_;
        }
        stream.Emit(
            corners[0], corners[1], corners[2], corners[2], coverage | ((coverage >> 16) << 24));
    }
    device.Submit(upload, 0);
    device.Read(expected);
    upload.clear();
    for (const auto& t : triangles) {
        stream.Emit(
            {t.x_[0], t.y_[0]},
            {t.x_[1], t.y_[1]},
            {t.x_[2], t.y_[2]},
            {t.x_[3], t.y_[3]},
            t.coverage_);
    }
    device.Submit(upload, 0);
    device.Read(actual);
    for (int y = 0; y < 128; ++y) {
        if (!std::equal(expected.Row(y).begin(), expected.Row(y).end(), actual.Row(y).begin())) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Check vertex order, coordinate bits and coverage before device transformation.
 * @param path Source contour set.
 * @param rule Fill convention shared by both tessellators.
 * @param smooth Whether to compare coverage vertices.
 * @param tolerance Chord error in device pixels.
 * @param device Optional offscreen device for pixel verification.
 * @param empty Accumulates matching zero-length results.
 * @throws std::runtime_error On GPU failure.
 * @return True for equal streams, including empty results.
 * @throws std::bad_alloc On geometry allocation failure.
 */
bool Compare(
    const Path&          path,
    FillRule             rule,
    bool                 smooth,
    float                tolerance,
    Xpu::Detail::Device* device,
    unsigned&            empty) {
    const auto source = Benchmark::Reference(path, rule);
    const auto bounds = SkRect::MakeWH(256, 256);
    Capture    reference;
    bool       linear = false;
    const int  count =
        smooth ? GrAATriangulator::PathToAATriangles(source, tolerance, bounds, &reference)
                : GrTriangulator::PathToTriangles(source, tolerance, bounds, &reference, &linear);
    std::vector<Xpu::Detail::Instance> triangles;
    const Xpu::Detail::TriangleStream  stream{triangles, 1, 1, 0xffffffff, 0, 0, 0};
    const int actual = Xpu::Detail::AppendTriangles(stream, path, rule, tolerance, smooth);
    if (count != actual || triangles.size() * 3 != std::size_t(count) ||
        reference.values_.size() != count * (smooth ? 3u : 2u)) {
        return false;
    }
    /*
     * The fourth strip corner repeats the last vertex. Only the first three
     * vertices represent the ordered triangle in the reference stream.
     */
    std::size_t index = 0;
    for (const auto& triangle : triangles) {
        if (triangle.x_[3] != triangle.x_[2] || triangle.y_[3] != triangle.y_[2] ||
            (triangle.coverage_ >> 24) != ((triangle.coverage_ >> 16) & 255)) {
            return false;
        }
        for (int i = 0; i < 3; ++i) {
            if (!std::isfinite(triangle.x_[i]) || !std::isfinite(triangle.y_[i])) {
                return false;
            }
            const float      alpha = float((triangle.coverage_ >> (8 * i)) & 255) * (1.f / 255.f);
            const std::array values{triangle.x_[i], triangle.y_[i], alpha};
            for (std::size_t j = 0; j < reference.stride_; ++j) {
                if (std::bit_cast<std::uint32_t>(values[j]) !=
                    std::bit_cast<std::uint32_t>(reference.values_[index++])) {
                    return false;
                }
            }
            if (!smooth && alpha != 1.f) {
                return false;
            }
        }
    }
    if (!count) {
        ++empty;
    }
    return !device || ComparePixels(*device, reference, triangles);
}

/**
 * @brief Exercise transverse rejection, angular ordering and the offset collapse threshold.
 * @param index Independent combination of scale, reflection, skew and separation.
 * @return A pair of adjacent strips and a pointed join in the same sweep.
 * @throws std::bad_alloc On command storage growth.
 */
Path SweepFixture(unsigned index) {
    /*
     * Keep the signs around zero and around the quarter-pixel threshold explicit.
     * Long edges approach the path limit while allowing a fractional translation.
     */
    constexpr std::array kGaps{
        -0.250001,
        -0.25,
        -0.249999,
        -0x1p-18,
        0.,
        0x1p-18,
        0.249999,
        0.25,
        0.250001,
        0.499999,
        0.5,
        0.500001,
        0.999999,
        1.,
        1.000001,
        2.};
    constexpr std::array kLengths{32., 80., 256., 1048575.875};
    const double         gap    = kGaps[index % kGaps.size()];
    const double         length = kLengths[(index / 16) % 4];
    const double         drift  = (int((index / 64) % 8) - 4) * 0.125;
    const double         phase  = ((index / 512) % 2) * 0.125;
    Path                 path;
    path.MoveTo({8, 1});
    path.LineTo({32, 1});
    path.LineTo({32 + drift, length});
    path.LineTo({8, length});
    path.Close();
    path.MoveTo({32 + gap, 1});
    path.LineTo({56, 1});
    path.LineTo({56, length});
    path.LineTo({32 + gap - drift, length});
    path.Close();
    path.MoveTo({8, 16});
    path.LineTo({48, 16 + gap});
    path.LineTo({8, 16.25 + drift});
    path.Close();
    const double sign   = (index & 1024) ? -1. : 1.;
    const double offset = sign < 0 ? 64 + phase : phase;
    if (index & 2048) {
        return TransformPath(path, {0, sign, 1, 0, phase, offset});
    }
    return TransformPath(path, {sign, 0, 0, 1, offset, phase});
}

/**
 * @brief Exercise exact coincidences and subpixel collapse without relying on random crossings.
 * @return Fixed fixtures including an empty path and a zero-area line.
 * @throws std::bad_alloc On path storage growth.
 */
std::array<Path, 18> Boundaries() {
    std::array<Path, 18> paths;
    paths[1].MoveTo({1, 1});
    paths[1].LineTo({100, 100});
    for (int i = 2; i <= 6; ++i) {
        paths[i].AddRectangle({1, 1}, 32, 32);
    }
    paths[3].AddRectangle({1, 1}, 32, 32);
    paths[4].MoveTo({1, 1});
    paths[4].LineTo({1, 33});
    paths[4].LineTo({33, 33});
    paths[4].LineTo({33, 1});
    paths[4].Close();
    paths[5].AddRectangle({33, 33}, 10, 10);
    paths[6].AddRectangle({16, 1}, 32, 32);
    paths[7].AddRectangle({5.5, 1}, 0.03125, 100);
    paths[8].MoveTo({0, 30});
    paths[8].QuadraticTo({50, -30}, {100, 30});
    paths[8].Close();
    paths[8].AddRectangle({20, -10}, 60, 10);
    paths[9].AddRectangle({-65536, -65536}, 131072, 131072);
    /*
     * Repeat the hardware area-integration fixtures with the actual Ganesh writers.
     * This separates tessellation defects from differences between AA models.
     */
    paths[10].MoveTo({4.25, 4.25});
    paths[10].LineTo({54.5, 11.25});
    paths[10].LineTo({15.75, 46.75});
    paths[10].Close();
    paths[11] = Detail::BuildStrokeOutline(paths[10], {}, 0.1, true);
    paths[12].MoveTo({3, 43});
    paths[12].QuadraticTo({31, 1}, {59, 43});
    paths[12].Close();
    paths[13].AddRectangle({1.25, 2.5}, 54, 38);
    paths[13].AddRectangle({12.25, 9.75}, 19, 20);
    paths[14].MoveTo({4, 4});
    paths[14].LineTo({57, 9});
    paths[14].LineTo({28, 23});
    paths[14].LineTo({52, 44});
    paths[14].LineTo({7, 39});
    paths[14].Close();
    paths[15].MoveTo({3, 4});
    paths[15].LineTo({55, 46});
    paths[15].LineTo({5, 44});
    paths[15].LineTo({58, 5});
    paths[15].Close();
    /*
     * Exceed both the retained page budget and the command capacity. Follow
     * immediately with a small path to catch stale links after releasing overflow.
     */
    for (unsigned i = 0; i < 2048; ++i) {
        paths[16].AddRectangle({double(i % 64) * 4, double(i / 64) * 4}, 2, 2);
    }
    paths[17].MoveTo({0, 0});
    paths[17].LineTo({3, 5});
    paths[17].LineTo({7, 0});
    paths[17].Close();
    paths[17].MoveTo({12, 12});
    return paths;
}

/**
 * @brief Check exact solid area independently of both reference writers.
 * @param boundaries Fixed fixtures with analytically known areas.
 * @return False if a nonempty fixture disappears or an area differs.
 * @throws std::bad_alloc If mesh storage cannot grow.
 */
bool CheckSolidAreas(std::span<const Path> boundaries) {
    /*
     * Use absolute triangle areas so opposite-winding overdraw cannot cancel.
     * All selected endpoints and intersections are exact binary fractions.
     */
    constexpr std::array<unsigned, 11> kCases{0, 1, 2, 3, 4, 5, 6, 7, 9, 16, 17};
    for (auto rule : {FillRule::WINDING, FillRule::EVEN_ODD}) {
        const bool                              winding = rule == FillRule::WINDING;
        const std::array<double, kCases.size()> expected{
            0,
            0,
            1024,
            winding ? 1024. : 0.,
            0,
            1124,
            winding ? 1504. : 960.,
            3.125,
            17179869184.,
            8192,
            17.5};
        std::vector<Xpu::Detail::Instance> triangles;
        const Xpu::Detail::TriangleStream  stream{triangles, 1, 1, 0xffffffff, 0, 0, 0};
        for (std::size_t i = 0; i < kCases.size(); ++i) {
            triangles.clear();
            (void)Xpu::Detail::AppendTriangles(stream, boundaries[kCases[i]], rule, 0.1, false);
            double area = 0;
            for (const auto& triangle : triangles) {
                const auto& x = triangle.x_;
                const auto& y = triangle.y_;
                area += 0.5 * std::abs(
                                  (double(x[1]) - x[0]) * (double(y[2]) - y[0]) -
                                  (double(x[2]) - x[0]) * (double(y[1]) - y[0]));
            }
            if (area != expected[i]) {
                std::fprintf(
                    stderr,
                    "area fixture=%u rule=%d actual=%g expected=%g\n",
                    kCases[i],
                    int(rule),
                    area,
                    expected[i]);
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Check cache hits and eviction against a fresh sequence of unclipped device triangles.
 * @param device Offscreen reference target with the same viewport as the tested renderer.
 * @return True for identical pixels after all translucent draws.
 * @throws std::bad_alloc On allocation failure.
 * @throws std::runtime_error On submission or readback failure.
 */
bool CheckWorkingSet(Xpu::Detail::Device& device) {
    Xpu::Detail::Renderer              renderer(128, 128, {});
    Image                              expected(128, 128), actual(128, 128);
    std::vector<Xpu::Detail::Instance> output;
    for (bool smooth : {false, true}) {
        for (unsigned count : {2, 8, 9, 17}) {
            output.clear();
            renderer.Clear(0);
            /*
             * Three cycles exercise hits, wraparound and misses after eviction. Change
             * colors every draw to detect stale payloads and incorrect painter order.
             */
            for (unsigned i = 0; i < count * 3; ++i) {
                const auto path  = Benchmark::TriangleFixture(i % count);
                const auto rule  = i % count % 2 ? FillRule::EVEN_ODD : FillRule::WINDING;
                const auto color = i % 3 ? 0x80800000u : 0x80000080u;
                renderer.Draw(path, {}, nullptr, rule, smooth, 0.1, color);
                const Xpu::Detail::TriangleStream stream{
                    output, 1. / 64, -1. / 64, color, smooth ? 0 : device.CenterBias()};
                (void)Xpu::Detail::AppendTriangles(stream, path, rule, 0.1, smooth);
            }
            device.Submit(output, 0);
            device.Read(expected);
            renderer.Read(actual);
            for (int y = 0; y < 128; ++y) {
                if (!std::ranges::equal(expected.Row(y), actual.Row(y))) {
                    std::fprintf(stderr, "cache paths=%u aa=%d row=%d\n", count, smooth, y);
                    return false;
                }
            }
        }
    }
    return true;
}

/**
 * @brief Measure regular triangulation without path construction or GPU submission.
 * @param smooth Whether the two writers should emit vertex coverage.
 * @param gpu Include the independent cost of recording a warm eight-path working set.
 * @return True if both writers agree on vertex counts and reach the tenfold target.
 * @throws std::bad_alloc On fixture or mesh allocation failure.
 * @throws std::runtime_error On device creation failure.
 */
bool Measure(bool smooth, bool gpu) {
    using Clock                = std::chrono::steady_clock;
    constexpr unsigned  kPaths = 256, kPasses = 8;
    std::vector<Path>   paths;
    std::vector<SkPath> sources;
    for (unsigned seed = 0; seed < kPaths; ++seed) {
        paths.push_back(Benchmark::TriangleFixture(seed));
        sources.push_back(Benchmark::Reference(paths.back(), FillRule::WINDING));
    }
    /*
     * Reuse both output allocations. Alternate measurement order and discard
     * the initial warmup pair to avoid charging setup to either implementation.
     */
    std::array<double, 7>              native{}, baseline{};
    std::vector<Xpu::Detail::Instance> triangles;
    Xpu::Detail::TriangleStream        stream{triangles, 1, 1, 0xffffffff, 0, 0, 0};
    Capture                            capture;
    const auto                         bounds = SkRect::MakeWH(256, 256);
    for (unsigned round = 0; round <= native.size(); ++round) {
        std::array<std::uint64_t, 2> counts{};
        for (unsigned phase = 0; phase < 2; ++phase) {
            const bool reference = (round + phase) % 2;
            const auto start     = Clock::now();
            for (unsigned pass = 0; pass < kPasses; ++pass) {
                for (unsigned i = 0; i < kPaths; ++i) {
                    if (reference) {
                        bool linear = false;
                        counts[1] += smooth ? GrAATriangulator::PathToAATriangles(
                                                  sources[i], 0.1f, bounds, &capture)
                                            : GrTriangulator::PathToTriangles(
                                                  sources[i], 0.1f, bounds, &capture, &linear);
                    } else {
                        triangles.clear();
                        counts[0] += Xpu::Detail::AppendTriangles(
                            stream, paths[i], FillRule::WINDING, 0.1, smooth);
                    }
                }
            }
            const auto elapsed =
                std::chrono::duration<double, std::nano>(Clock::now() - start).count();
            if (round) {
                (reference ? baseline : native)[round - 1] = elapsed / (kPasses * kPaths);
            }
        }
        if (!counts[0] || counts[0] != counts[1]) {
            throw std::runtime_error("Triangle benchmark vertex count mismatch");
        }
    }
    std::ranges::sort(native);
    std::ranges::sort(baseline);
    const double ratio = baseline[3] / native[3];
    std::printf(
        "rebuild aa=%d picasso_ns=%.1f skia_ns=%.1f ratio=%.4f target_10x=%d\n",
        smooth,
        native[3],
        baseline[3],
        ratio,
        ratio >= 10);
    if (gpu) {
        /*
         * Report cache lookup and recording separately. Clearing drops unsubmitted
         * geometry and deliberately excludes upload, rasterization and readback.
         */
        Xpu::Detail::Renderer renderer(128, 128, {});
        constexpr unsigned    kDraws = 65536;
        for (int round = 0; round < 2; ++round) {
            const auto start = Clock::now();
            for (unsigned i = 0; i < kDraws; ++i) {
                renderer.Clear(0);
                renderer.Draw(
                    paths[i % 8], {}, nullptr, FillRule::WINDING, smooth, 0.1, 0xffffffff);
            }
            if (round) {
                const auto elapsed =
                    std::chrono::duration<double, std::nano>(Clock::now() - start).count();
                std::printf(
                    "record_only aa=%d working_set=8 picasso_ns=%.1f\n", smooth, elapsed / kDraws);
            }
        }
    }
    return ratio >= 10;
}

}

/**
 * @brief Compare both fill rules and both sampling modes for every fixture.
 * @param argc Number of arguments including the executable.
 * @param argv Use --gpu for readback, --bench for timings and --require-10x for enforcement.
 * @return Nonzero on any difference.
 */
int main(int argc, char** argv) {
    bool gpu = false, bench = false, require = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view option = argv[i];
        if (option == "--gpu") {
            gpu = true;
        } else if (option == "--bench") {
            bench = true;
        } else if (option == "--require-10x") {
            bench   = true;
            require = true;
        } else {
            return 2;
        }
    }
    if (bench) {
        const bool binary = Measure(false, gpu);
        const bool aa     = Measure(true, gpu);
        return require && !(binary && aa);
    }
    auto device = gpu ? Xpu::Detail::OpenDevice(128, 128, {}) : nullptr;
    if (device && !CheckWorkingSet(*device)) {
        return 1;
    }
    const auto boundaries = Boundaries();
    if (!CheckSolidAreas(boundaries)) {
        return 1;
    }
    unsigned   empty = 0, readbacks = 0;
    unsigned   total = 0, errors = 0;
    const auto sweepStart = 32768 + boundaries.size();
    for (unsigned seed = 0; seed < sweepStart + 4096; ++seed) {
        auto path = seed < 32768        ? Benchmark::TriangleFixture(seed)
                    : seed < sweepStart ? boundaries[seed - 32768]
                                        : SweepFixture(seed - sweepStart);
        /*
         * Cover non-dyadic coordinates, highly unequal axes and nearly coincident edges.
         */
        if (seed >= 16384 && seed < 32768) {
            const auto scale = std::array{0.0023, 0.131, 1.017, 2.414}[seed % 4];
            path             = TransformPath(path, {scale, 0.027, -0.023, 1.13, 0.031, -0.009});
        }
        const bool sample = seed < 128 || (seed >= 32640 && seed < sweepStart) ||
                            (seed >= sweepStart && (seed - sweepStart) % 31 == 0);
        auto* target = sample ? device.get() : nullptr;
        for (auto rule : {FillRule::WINDING, FillRule::EVEN_ODD}) {
            for (bool smooth : {false, true}) {
                ++total;
                const float tolerance =
                    seed >= 32768 ? 0.1f : std::array{0.1f, 0.25f, 0.5f, 0.0625f}[seed % 4];
                readbacks += target != nullptr;
                if (!Compare(path, rule, smooth, tolerance, target, empty) && ++errors <= 12) {
                    std::fprintf(stderr, "seed=%u rule=%d aa=%d\n", seed, int(rule), smooth);
                }
            }
        }
    }
    std::printf(
        "triangle_streams=%u empty=%u gpu_pairs=%u differences=%u\n",
        total,
        empty,
        readbacks,
        errors);
    return errors != 0;
}
