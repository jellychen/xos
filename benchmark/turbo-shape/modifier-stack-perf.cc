/**
 * @file modifier-stack-perf.cc
 * @brief Separates cold, invalidated and cached previews over the same deformation stack.
 */

#include "surface-state.h"
#include "surface-topology.h"

#include <surface/modifier/modifier-stack.h>
#include <surface/operator/deformation/op.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;
using XOS::TS::Math3D::CoordinateDir;

/**
 * @brief Adds four operations with different dependencies and execution costs.
 * @param stack Empty stack with closed surfaces required.
 */
void Configure(ModifierStack& stack) {
    stack.Append([](auto& work) { return DeformationOps::OP(work).MirrorX(); });
    stack.Append([](auto& work) {
        glm::mat4 matrix(1.0f);
        matrix[0][1] = 0.125f;
        return DeformationOps::OP(work).Transform(matrix);
    });
    stack.Append([](auto& work) {
        return DeformationOps::OP(work).Taper(nullptr, CoordinateDir::PZ, 0.25f);
    });
    stack.Append([](auto& work) {
        return DeformationOps::OP(work).Contort(nullptr, CoordinateDir::PX, 12.0f);
    });
}

/**
 * @brief Times preview requests, then checks the output independently.
 * @param name CSV label.
 * @param count Odd repetition count excluding warmup.
 * @param preview Closure that performs one evaluation and returns its result.
 * @return Digest of the final ordered mesh and its test attributes.
 */
template <class Preview>
uint64_t Measure(const char* name, size_t count, const Preview& preview) {
    using Clock = std::chrono::steady_clock;
    std::vector<double> times;
    times.reserve(count);
    auto value = preview();
    RequireSurface(bool(value), "Rejected warmup");
    for (size_t i = 0; i < count; ++i) {
        value.reset();
        const auto begin   = Clock::now();
        value              = preview();
        const auto elapsed = std::chrono::duration<double, std::milli>(Clock::now() - begin);
        RequireSurface(bool(value), "Rejected timed preview");
        times.push_back(elapsed.count());
    }

    CheckTopology(*value, 0, 0);
    const auto digest = SurfaceDigest(SurfaceState(*value));
    std::sort(times.begin(), times.end());
    std::printf("%s,%.7f,%llu\n", name, times[count / 2], static_cast<unsigned long long>(digest));
    return digest;
}

}

/**
 * @brief Exercises a four-stage stack, keeping validation and preview isolation enabled.
 * @param argc Number of arguments.
 * @param argv Optional width, height, triangle flag, odd repeat count and commit timing flag.
 * @return Zero for valid identical previews and an intact input version.
 */
int main(int argc, char** argv) {
    const unsigned width     = argc > 1 ? std::stoul(argv[1]) : 256;
    const unsigned height    = argc > 2 ? std::stoul(argv[2]) : 208;
    const bool     triangles = argc <= 3 || std::stoi(argv[3]) != 0;
    const unsigned count     = argc > 4 ? std::stoul(argv[4]) : 9;
    RequireSurface(count % 2 == 1, "Expected an odd repetition count");
    const auto root = MakeSample(SampleKind::TORUS, width, height, triangles, 42);
    LabelSurface(*root, 42);
    const auto original = SurfaceState(*root);
    const auto fresh    = Measure("fresh", count, [&] {
        ModifierStack stack(true);
        Configure(stack);
        return stack.Preview(*root);
    });

    /*
     * Force identical computation for changed parameters while keeping the source
     * fixed. Comparing each result to a cold run catches stale suffix versions.
     */
    ModifierStack stack(true);
    Configure(stack);
    const auto all    = Measure("all-stages", count, [&] {
        stack.Invalidate();
        return stack.Preview(*root);
    });
    const auto last   = Measure("last-stage", count, [&] {
        stack.Invalidate(3);
        return stack.Preview(*root);
    });
    const auto cached = Measure("cached", 100 * count + 1, [&] { return stack.Preview(*root); });
    RequireSurface(
        fresh == all && all == last && last == cached && SurfaceState(*root) == original,
        "Evaluation mode changed the requested geometry");
    if (argc > 5 && std::stoi(argv[5])) {
        /*
         * Include the final triangle contact audit, publication and cache
         * disposal. Use a fresh stack and source version on every iteration.
         */
        const auto committed = Measure("commit", count, [&] {
            ModifierStack edits(true);
            Configure(edits);
            auto version = root->MakeSnapshot();
            RequireSurface(edits.Apply(*version) && edits.IsEmpty(), "Commit failed");
            return version;
        });
        RequireSurface(
            committed == fresh && SurfaceState(*root) == original,
            "Committed surface differs from its preview");
    }
}
