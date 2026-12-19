/**
 * @file tube-perf.cc
 * @brief Measures complete tube builds including topology and contact validation.
 */

#include <lathe/tube.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <stdexcept>
#include <vector>

namespace {

using namespace XOS::TS::Lathe;

/**
 * @brief Measures three independent topologies on the same paths at multiple sizes.
 * @param divisions Number of path intervals.
 * @param loop Whether to join the ends.
 * @param hollow Whether to create a bore.
 */
void Measure(size_t divisions, bool loop, bool hollow) {
    constexpr size_t kSides = 16;
    TubeOptions      options{
             .sides_       = kSides,
             .divisions_   = divisions,
             .closed_      = loop,
             .inner_ratio_ = hollow ? .6f : 0.f};
    std::array<glm::vec3, 24> path;
    for (size_t i = 0; i < path.size(); ++i) {
        const double t     = double(i) / (path.size() - !loop);
        const double angle = 2 * std::numbers::pi * t;
        path[i] = loop ? glm::vec3(10 * std::cos(angle), 10 * std::sin(angle), std::sin(3 * angle))
                       : glm::vec3(3 * std::cos(angle), 3 * std::sin(angle), 60 * t);
    }
    const size_t faces  = kSides * (divisions * (1 + hollow) + 2 * !loop);
    const float  radius = float(60.0 / (divisions * 2 * std::sin(std::numbers::pi / kSides)));
    std::vector<double> times;
    for (size_t run = 0; run < (faces > 60000 ? 10u : 32u); ++run) {
        path[5].x += .0001f;
        const auto begin = std::chrono::steady_clock::now();
        const auto mesh  = Tube::Build(path, radius, options);
        const auto stop  = std::chrono::steady_clock::now();
        if (!mesh || mesh->FacesCount() != faces) {
            throw std::runtime_error("Tube rejected or truncated");
        }
        if (run) {
            times.push_back(std::chrono::duration<double, std::milli>(stop - begin).count());
        }
    }
    std::sort(times.begin(), times.end());
    std::printf(
        "%s,%zu,%zu,%.5f,%.5f\n",
        loop ? "loop" : (hollow ? "pipe" : "tube"),
        faces,
        times.size(),
        times[times.size() / 2],
        times[times.size() * 95 / 100]);
}

}

/**
 * @brief Runs an edit on every iteration and prints median and tail latencies.
 * @return Zero if all measured builds produce a complete mesh.
 */
int main() {
    std::puts("case,faces,runs,median_ms,p95_ms");
    for (size_t count : {128, 640, 6400}) {
        Measure(count, false, false);
        Measure(count, true, false);
        Measure(count / 2, false, true);
    }
    return 0;
}
