/**
 * @file center-split-perf.cc
 * @brief Compares indexed center movement with a fully inspected COW edit on each sample.
 */

#include "surface-state.h"
#include "surface-topology.h"

#include <surface/operator/face/op.h>
#include <surface/operator/face/op-center-split-context.h>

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
 * @brief Replays the same absolute heights, alternating which method runs first.
 * @param width Number of cells across the control sheet.
 * @param repeats Measured movements after the first complete pair.
 */
void Measure(unsigned width, unsigned repeats) {
    auto mesh = MakeSample(SampleKind::SHEET, width, width, false, 0);
    LabelSurface(*mesh, 23);
    const auto   original = mesh->MakeSnapshot();
    const Vertex center(mesh->VerticesSize());
    const Face   face(width / 2 * (width + 1));
    auto         session = std::make_shared<FaceOps::OPCenterSplitContext>(mesh);
    const auto   start   = Clock::now();
    RequireSurface(FaceOps::OP(mesh).CenterSplit(face, session), "Split refused");
    const double build = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    const auto   flat  = mesh->GetPosition(center);
    auto         reference = mesh->MakeSnapshot();

    std::array<std::vector<double>, 2> times;
    for (unsigned i = 0; i <= repeats; ++i) {
        const float height = float(1 + i % 5) / (8 * width);
        for (unsigned j = 0; j < 2; ++j) {
            const auto method = (i + j) % 2;
            const auto begin  = Clock::now();
            bool       accepted;
            if (method == 0) {
                auto work = reference->MakeSnapshot();
                work->SetPosition(center, Point(flat[0], flat[1], height));
                accepted = reference->TryCommit(*work);
            } else {
                accepted = session->SetOffset(height);
            }
            const auto elapsed = std::chrono::duration<double, std::milli>(Clock::now() - begin);
            RequireSurface(accepted, "Valid center movement refused");
            if (i) {
                times[method].push_back(elapsed.count());
            }
        }
        RequireSurface(
            mesh->GetPosition(center)[2] == height &&
                SurfaceState(*mesh) == SurfaceState(*reference),
            "Indexed movement differs from full inspection");
    }
    CheckTopology(*mesh, 1, 1);
    RequireSurface(
        original->VerticesCount() + 1 == mesh->VerticesCount() &&
            original->FacesCount() + 3 == mesh->FacesCount(),
        "Unexpected fan topology");
    for (auto& samples : times) {
        std::sort(samples.begin(), samples.end());
    }
    std::printf(
        "%zu,%u,%.7f,%.7f,%.7f,%.7f,%.7f\n",
        original->FacesCount(),
        repeats,
        build,
        times[0][repeats / 2],
        times[1][repeats / 2],
        times[0].back(),
        times[1].back());
}

}

/**
 * @brief Reports setup separately from repeated checked center movements.
 * @return Zero after verifying all timed versions against full inspection.
 */
int main() {
    try {
        std::puts("source_faces,repeats,split_ms,full_ms,indexed_ms,full_max_ms,indexed_max_ms");
        for (unsigned width : {32u, 128u, 320u}) {
            Measure(width, width == 320 ? 7 : 17);
        }
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Center split benchmark failed: %s\n", error.what());
        return 1;
    }
}
