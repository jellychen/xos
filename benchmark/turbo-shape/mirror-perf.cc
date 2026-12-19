/**
 * @file mirror-perf.cc
 * @brief Measures evaluated mirrors and interactive seam edits on regular control grids.
 */

#include "surface-sample.h"
#include "surface-topology.h"

#include <surface/doctor/doctor.h>
#include <surface/modifier/mirror-editor.h>
#include <surface/modifier/mirror.h>
#include <surface/modifier/modifier-stack.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <exception>
#include <vector>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;
using Clock = std::chrono::steady_clock;

/**
 * @brief Measures fresh geometry, an actual transform and repeated preview of unchanged inputs.
 * @param width Number of cells in each control dimension.
 * @param repeats Timed calls per operation after warm-up.
 */
void Measure(unsigned width, unsigned repeats) {
    auto       source = MakeSample(SampleKind::SHEET, width, width, false, 0);
    const auto saved  = source->MakeSnapshot();
    Mirror     mirror;
    mirror.axes_     = {true, true, false};
    mirror.clipping_ = true;
    ModifierStack stack;
    stack.Append(mirror);
    MirrorEditor drag(source, mirror);
    MirrorEditor ordinary(source, mirror);
    RequireSurface(drag.PrepareTransform(), "Cannot prepare a real drag");
    constexpr size_t                            kMethods = 6;
    const std::array                            vertices{Vertex(0)};
    std::array<std::vector<double>, kMethods>   samples;
    std::array<std::shared_ptr<Mesh>, kMethods> results;
    for (unsigned i = 0; i <= repeats; ++i) {
        for (unsigned step = 0; step < kMethods; ++step) {
            const auto       op      = (step + i) % kMethods;
            auto             control = source->MakeSnapshot();
            const std::array targets{Point(.5, -.5, Scalar(1 + i % 3) / (8 * width))};
            glm::mat4        matrix(1.f);
            matrix[3] = glm::vec4(ToGLM(targets[0]), 1.f);
            MirrorEditor          build(source, mirror);
            const auto            start = Clock::now();
            std::shared_ptr<Mesh> result;
            if (op == 0) {
                result = mirror.Preview(*source);
            } else if (op == 1) {
                result = mirror.Edit(*control, vertices, targets);
            } else if (op == 2) {
                result = stack.Preview(*source);
            } else if (op == 3) {
                result = ordinary.PreviewTransform(vertices, matrix);
            } else if (op == 4) {
                result = drag.PreviewTransform(vertices, matrix);
            } else if (build.PrepareTransform()) {
                result = build.Preview();
            }
            const auto elapsed =
                std::chrono::duration<double, std::milli>(Clock::now() - start).count();
            const auto n = 2 * width;
            RequireSurface(
                result && result->FacesCount() == n * n &&
                    result->VerticesCount() == (n + 1) * (n + 1) &&
                    result->EdgesCount() == 2 * n * (n + 1),
                "Unwelded mirror result");
            const auto center = result->GetPosition(Vertex(0));
            RequireSurface(
                center[0] == 0 && center[1] == 0 &&
                    center[2] == ((op == 1 || op == 3 || op == 4) ? targets[0][2] : 0),
                "Clip position or cached version incorrect");
            if (i) {
                samples[op].push_back(elapsed);
            }
            results[op] = std::move(result);
        }
    }
    RequireSurface(source->SharesStateWith(*saved), "Benchmark changed original control");
    for (auto v : results[3]->Vertices()) {
        RequireSurface(
            results[3]->GetPosition(v) == results[4]->GetPosition(v),
            "Prepared preview moved a different point");
    }
    const char* operations[]{"preview", "edit", "cached", "drag", "prepared", "prepare"};
    for (size_t i = 0; i < results.size(); ++i) {
        CheckTopology(*results[i], 1, 1);
        RequireSurface(Doctor::Inspect(*results[i]).IsCleanSurface(), "Invalid mirror");
        auto& times = samples[i];
        std::sort(times.begin(), times.end());
        std::printf(
            "%s,%zu,%zu,%u,%.7f,%.7f\n",
            operations[i],
            source->FacesCount(),
            results[i]->FacesCount(),
            repeats,
            times[repeats / 2],
            times.back());
    }
}

}

/**
 * @brief Prints the per-operation median and maximum of each grid.
 * @return Zero after checking every evaluated size.
 */
int main() {
    try {
        std::puts("operation,control_faces,result_faces,repeats,median_ms,max_ms");
        for (auto width : {16u, 64u, 160u}) {
            Measure(width, width == 160 ? 7 : 17);
        }
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Mirror benchmark failed: %s\n", error.what());
        return 1;
    }
}
