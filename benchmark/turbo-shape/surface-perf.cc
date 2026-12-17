/**
 * @file surface-perf.cc
 * @brief Measures history and local edits on the same labeled surface in each executable.
 */

#include "surface-state.h"
#include "surface-topology.h"

#include <surface/operator/edge/op.h>

#include <chrono>
#include <cstdio>
#include <string>

namespace {
using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;

/**
 * @brief Measures complete operations, including destruction of short-lived snapshots.
 * @param name CSV operation label.
 * @param iterations Number of calls after warmup.
 * @param run Callable returning an observable result for each iteration.
 */
template <class Operation>
void Measure(const char* name, unsigned iterations, const Operation& run) {
    using Clock       = std::chrono::steady_clock;
    uint64_t checksum = 0;
    for (unsigned i = 0; i < 8; ++i) {
        checksum += run(i);
    }

    const auto start = Clock::now();
    for (unsigned i = 0; i < iterations; ++i) {
        checksum += run(i);
    }
    const double elapsed = std::chrono::duration<double, std::nano>(Clock::now() - start).count();
    std::printf(
        "%s,%u,%.3f,%llu\n",
        name,
        iterations,
        elapsed / iterations,
        static_cast<unsigned long long>(checksum));
}
}

/**
 * @brief Benchmarks a closed torus with eleven property columns, including four custom labels.
 * @param argc Number of command-line arguments.
 * @param argv Optional grid width, grid height and repetition count.
 * @return Zero after checking the retained root and both rollback branches.
 */
int main(int argc, char** argv) {
    const unsigned width  = argc > 1 ? std::stoul(argv[1]) : 256;
    const unsigned height = argc > 2 ? std::stoul(argv[2]) : 208;
    const unsigned count  = argc > 3 ? std::stoul(argv[3]) : 3000;
    RequireSurface(count >= 16, "At least sixteen iterations are required");

    const auto root = MakeSample(SampleKind::TORUS, width, height, true, 42);
    LabelSurface(*root, 42);
    CheckTopology(*root, 0, 0);
    const auto saved   = SurfaceState(*root);
    auto       current = root->MakeSnapshot();
    auto       branch  = root->MakeSnapshot();
    branch->SetPosition(Vertex(0), Point(4, 0, 0));
    const auto changed = SurfaceState(*branch);
    RequireSurface(saved != changed, "Unchanged benchmark branch");

    /*
     * Separate pure history operations from representative edit and restore cycles.
     * Keep a live parent throughout the test so every write exercises detachment.
     */
    Measure("snapshot", count, [&](unsigned i) {
        const auto copy = root->MakeSnapshot();
        return copy->GetHalfedge(Vertex(i % copy->VerticesCount())).Index();
    });
    Measure("restore", count, [&](unsigned i) {
        *current = i % 2 ? *root : *branch;
        return std::bit_cast<uint32_t>(current->GetPosition(Vertex(0))[0]);
    });
    RequireSurface(
        SurfaceState(*current) == (count % 2 ? changed : saved), "Incorrect restored branch");

    Measure("move-undo", count, [&](unsigned i) {
        const Vertex vertex((i * 1031u) % root->VerticesCount());
        current->SetPosition(vertex, current->GetPosition(vertex) + Point(0, 0, 0.125f));
        const auto z = std::bit_cast<uint32_t>(current->GetPosition(vertex)[2]);
        *current     = *root;
        return z;
    });
    Measure("split-undo", count, [&](unsigned i) {
        const auto vertex =
            EdgeOps::OP(current).CenterSplit(Edge((i * 1019u) % root->EdgesCount()));
        RequireSurface(vertex.IsValid(), "Edge split rejected");
        const auto result = current->HalfedgesCount();
        *current          = *root;
        return result;
    });
    Measure("scan", std::max(16u, count / 100), [&](unsigned) {
        uint64_t sum = 0;
        for (const auto h : root->Halfedges()) {
            sum += root->ToVertex(h).Index();
        }
        return sum;
    });

    RequireSurface(
        SurfaceState(*root) == saved && SurfaceState(*current) == saved &&
            SurfaceState(*branch) == changed,
        "Benchmark changed a retained version");
    return 0;
}
