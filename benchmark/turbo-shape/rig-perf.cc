/**
 * @file rig-perf.cc
 * @brief Measures editor latency with full mesh validation and checks every posed vertex.
 */

#include "rig/rig.h"
#include "soup/doctor/doctor.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdio>
#include <numbers>
#include <source_location>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {

using namespace XOS::TS;
using namespace XOS::TS::Rig;
using Clock = std::chrono::steady_clock;
using Point = glm::dvec3;

/**
 * @brief Halts the measurement if any required result is missing or incorrect.
 * @param valid Required invariant.
 * @param site Location of the failed check.
 * @throws std::runtime_error When a frame cannot be used.
 */
void Check(bool valid, std::source_location site = std::source_location::current()) {
    if (!valid) {
        std::fprintf(stderr, "Invalid rig performance sample at line %u\n", site.line());
        throw std::runtime_error("Rig correctness check failed");
    }
}

/**
 * @brief Builds an indexed, closed, triangular tapered limb with fan caps.
 * @param sides Samples along one circle.
 * @param rings Cross sections between root and wrist inclusive.
 * @param weights Two logical influences varying linearly around the elbow.
 * @return Arm of length two in mesh coordinates.
 */
Soup Limb(uint32_t sides, uint32_t rings, std::vector<Weights>& weights) {
    const uint32_t count = sides * rings;
    Soup           mesh(count + 2, 0, 0, 0, 0, 6 * count, 0, 2 * count, 0);
    auto           points    = mesh.Vertices().View();
    auto           triangles = mesh.FacesIndices().View();
    std::ranges::fill(mesh.FacesVerticesCount().View(), 3);
    weights.reserve(count + 2);
    for (uint32_t v = 0; v < count; ++v) {
        const double t      = (v % sides) * 2 * std::numbers::pi / sides;
        const double y      = 2.0 * (v / sides) / (rings - 1);
        const double radius = 0.15 + 0.02 * y;
        points[v]           = {radius * std::cos(t), y, radius * std::sin(t)};
        const double w      = std::clamp(points[v].y - 0.5, 0.0, 1.0);
        weights.push_back({
            {0, 1 - w},
            {1,     w}
        });

        /*
         * Split each side cell along a common diagonal. The last row of slots
         * stores the two end fans, reusing both boundary rings.
         */
        const auto                    next = v % sides + 1 == sides ? v + 1 - sides : v + 1;
        const std::array<uint32_t, 6> pair =
            v + sides < count
                ? std::array<uint32_t, 6>{v, v + sides, next, next, v + sides, next + sides}
                : std::array<uint32_t, 6>{count, v % sides, next % sides, count + 1, next, v};
        std::ranges::copy(pair, triangles.begin() + 6 * v);
    }
    points[count]     = {0, 0, 0};
    points[count + 1] = {0, 2, 0};
    weights.push_back({
        {0, 1}
    });
    weights.push_back({
        {1, 1}
    });
    return mesh;
}

/**
 * @brief Evaluates a known two-segment rotation without using any solver matrices.
 * @param source Original rigid arm.
 * @param result Validated mesh at this time.
 * @param height Requested end of the forearm along the vertical axis.
 * @param mode Blending method under test.
 * @return Largest Euclidean discrepancy over the entire mesh.
 */
double Error(const Soup& source, const Soup& result, double height, Skinning mode) {
    Check(source.Vertices().Count() == result.Vertices().Count());
    Check(std::ranges::equal(source.FacesIndices().View(), result.FacesIndices().View()));
    const double               cosine = 0.5 * height;
    const double               sine   = std::sqrt(1 - cosine * cosine);
    const std::complex<double> turn(std::sqrt(0.5 * (1 + cosine)), std::sqrt(0.5 * (1 - cosine)));
    double                     maximum = 0;
    for (uint32_t i = 0; i < source.Vertices().Count(); ++i) {
        const Point  p(source.GetPosition(i));
        const Point  a(cosine * p.x + sine * p.y, cosine * p.y - sine * p.x, p.z);
        const Point  b(cosine * p.x + sine * (2 - p.y), cosine * p.y + sine * p.x, p.z);
        const double weight   = std::clamp(p.y - 0.5, 0.0, 1.0);
        Point        expected = glm::mix(a, b, weight);
        if (mode == Skinning::DUAL_QUATERNION) {
            /*
             * Express the planar motion with complex half angles. The upper bone
             * rotates around zero, the lower also translates by twice the sine.
             */
            const auto blended = std::conj(turn) * (1 - weight) + turn * weight;
            const auto moved =
                (blended * std::complex<double>(p.x, p.y) + 2 * sine * weight * std::conj(turn)) /
                std::conj(blended);
            expected = Point(moved.real(), moved.imag(), p.z);
        }
        const double error = glm::distance(Point(result.GetPosition(i)), expected);
        Check(error < 2e-6);
        maximum = std::max(maximum, error);
    }
    return maximum;
}

/**
 * @brief Reads elapsed time in milliseconds.
 * @param start Monotonic timestamp just before the measured operation.
 * @return Elapsed milliseconds.
 */
double Milliseconds(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

/**
 * @brief Prints nearest-rank latency statistics with no excluded outliers.
 * @param operation Name of the measured public call.
 * @param times Measured durations in milliseconds, sorted in place.
 */
void Report(const char* operation, std::vector<double>& times) {
    std::ranges::sort(times);
    std::printf(
        "%s n=%zu p50=%.6f p95=%.6f max=%.6f ms\n",
        operation,
        times.size(),
        times[(times.size() - 1) / 2],
        times[(95 * times.size() - 1) / 100],
        times.back());
}

/**
 * @brief Times repeated interactive drags and timeline jumps on a single rig.
 * @param sides Perimeter resolution.
 * @param rings Longitudinal resolution.
 * @param frames Number of measured operations in each group.
 * @param mode Policy applied to the same closed mesh and control inputs.
 */
void Measure(uint32_t sides, uint32_t rings, unsigned frames, Skinning mode) {
    std::vector<Weights>      weights;
    const auto                mesh = Limb(sides, rings, weights);
    Session                   rig;
    const std::array<Bone, 2> bones{
        {{"Upper"}, {"Lower", {0, 1, 0}, {0, 2, 0}, 0}}
    };
    const auto start = Clock::now();
    Check(bool(rig.Bind(mesh, bones, weights)));
    const double bindTime = Milliseconds(start);
    Check(bool(rig.SetSkinning(mode)));
    IKConstraint arm;
    arm.root_   = 0;
    arm.target_ = {
        {0, 2, 0},
        Point(1, 0, 0)
    };
    Check(bool(rig.SetIK(1, arm)));
    Check(bool(rig.KeyIK(1)));
    Check(bool(rig.KeyIK(
        1,
        1,
        {
            {0, 1.6, 0},
            Point(1, 0, 0)
    })));
    std::printf(
        "Rig mesh %s vertices=%zu triangles=%zu manual bind=%.3f ms\n",
        mode == Skinning::LINEAR ? "linear" : "dual",
        size_t(mesh.Vertices().Count()),
        size_t(mesh.FacesCount()),
        bindTime);
    std::fflush(stdout);

    /*
     * Warm all paths outside the timed regions. Sample bypasses mesh evaluation.
     * Play and drag include every mesh validation performed by the editor.
     */
    std::vector<BoneTransform> skeleton;
    std::vector<double>        sample, play, drag;
    Check(bool(rig.Sample(0.5, skeleton)));
    Check(bool(rig.SetFrame(0.5)));
    Check(bool(rig.SetIKTarget(
        1,
        {
            {0, 1.9, 0},
            Point(1, 0, 0)
    })));
    for (unsigned i = 0; i < 10000; ++i) {
        const double t      = (i * 7919 % 10000) * 0.0001;
        const auto   now    = Clock::now();
        const auto   status = rig.Sample(t, skeleton);
        sample.push_back(Milliseconds(now));
        Check(status && glm::distance(skeleton[1].tail_, Point(0, 2 - 0.4 * t, 0)) < 1e-9);
    }
    Report("Sample", sample);
    constexpr size_t kCacheBytes = 64 * 1024 * 1024;
    rig.SetPlaybackCache(kCacheBytes);
    double maximum = 0;
    for (unsigned i = 0; i < frames; ++i) {
        const double t      = (double((i * 17) % frames) + 0.5) / frames;
        const auto   now    = Clock::now();
        const auto   status = rig.SetFrame(t);
        play.push_back(Milliseconds(now));
        Check(bool(status));
        maximum = std::max(maximum, Error(mesh, *rig.Preview(), 2 - 0.4 * t, mode));
    }
    Report("SetFrame cold", play);

    /*
     * Repeat the same motion only after each unique frame passed the independent
     * check. Use a different traversal order and verify all positions again.
     */
    std::vector<double> loop;
    for (unsigned i = 0; i < frames; ++i) {
        const double t      = (i + 0.5) / frames;
        const auto   now    = Clock::now();
        const auto   status = rig.SetFrame(t);
        loop.push_back(Milliseconds(now));
        Check(bool(status));
        maximum = std::max(maximum, Error(mesh, *rig.Preview(), 2 - 0.4 * t, mode));
    }
    Check(rig.PlaybackBytes() > 0 && rig.PlaybackBytes() <= kCacheBytes);
    Report("SetFrame cached", loop);
    std::printf("Playback charge %zu bytes\n", rig.PlaybackBytes());
    rig.SetPlaybackCache(0);
    std::vector<double> repeated;
    const auto          retained = rig.Preview();
    for (unsigned i = 0; i < 500; ++i) {
        const auto now    = Clock::now();
        const auto status = rig.SetFrame(rig.Frame());
        repeated.push_back(Milliseconds(now));
        Check(status && rig.Preview() == retained);
    }
    Report("SetFrame unchanged", repeated);
    const auto saved = rig.TakeSnapshot();
    const auto shown = rig.Preview();
    Check(bool(rig.BeginEdit()));
    for (unsigned i = 0; i < frames; ++i) {
        const double height = 1.65 + 0.3 * i / frames;
        const auto   now    = Clock::now();
        const auto   status = rig.SetIKTarget(
            1,
            {
                {0, height, 0},
                Point(1, 0, 0)
        });
        drag.push_back(Milliseconds(now));
        Check(bool(status));
        maximum = std::max(maximum, Error(mesh, *rig.Preview(), height, mode));
    }
    Report("SetIKTarget", drag);
    Check(rig.Preview()->IsManifoldSurface(true) && SoupDoctor::Inspect(*rig.Preview()).IsClean());
    rig.CancelEdit();
    Check(rig.TakeSnapshot() == saved && rig.Preview() == shown);
    std::printf(
        "Verified %zu vertex samples, max error %.9g\n",
        size_t(3 * frames) * mesh.Vertices().Count(),
        maximum);
    std::fflush(stdout);
}

}

/**
 * @brief Runs small interactive and optional high-resolution editor workloads.
 * @param argc Number of arguments.
 * @param argv Pass --large to include the 100,000 triangle case.
 * @return Zero when all reference checks succeed.
 */
int main(int argc, char** argv) {
    for (const auto mode : {Skinning::LINEAR, Skinning::DUAL_QUATERNION}) {
        Measure(32, 17, 100, mode);
        Measure(80, 65, 50, mode);
        if (argc == 2 && std::string_view(argv[1]) == "--large") {
            Measure(250, 200, 25, mode);
        }
    }
    return 0;
}
