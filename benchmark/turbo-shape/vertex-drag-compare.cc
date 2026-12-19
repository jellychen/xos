/**
 * @file vertex-drag-compare.cc
 * @brief Times the public drag context in batches and compares every frame with the requested
 * height.
 */

#include <surface/embedded/shapes.h>
#include <surface/operator/vertex/op.h>

#if defined(TS_BENCH_LEGACY)
#include <surface/operator/vertex/op_expand_and_shrink_context.h>
#else
#include <surface/doctor/doctor.h>
#include <surface/operator/vertex/op-expand-and-shrink-context.h>
#endif

#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

namespace {

#if defined(TS_BENCH_LEGACY)
using namespace DG::Components::Geo::Solid::Surface;
namespace Edit = DG::Components::Geo::Solid::Surface::Operator_Vertices;
#else
using namespace XOS::TS::Surface;
namespace Edit = XOS::TS::Surface::VertexOps;
#endif

/**
 * @brief Reads the same coordinate slot in both independent builds.
 * @param mesh Retained parent or live mesh.
 * @param vertex Vertex in the unchanged grid.
 * @return Borrowed position.
 */
const auto& Position(const Mesh& mesh, Vertex vertex) {
#if defined(TS_BENCH_LEGACY)
    return mesh.position(vertex);
#else
    return mesh.GetPosition(vertex);
#endif
}

}

/**
 * @brief Reports resolution, first call and average frame in microseconds, and position digest.
 * @param argc Number of arguments.
 * @param argv Optional grid resolution and --no-parent to disable the external snapshot.
 * @return Nonzero for a rejected movement, changed parent or unexpected coordinate.
 */
int main(int argc, char** argv) {
    using Clock             = std::chrono::steady_clock;
    constexpr size_t kSteps = 8192;
    const size_t     n      = argc > 1 ? std::stoul(argv[1]) : 256;
    const bool       single = argc == 3 && std::string_view(argv[2]) == "--no-parent";
    if (n < 4 || n > 2048 || argc > 3 || (argc == 3 && !single)) {
        return 1;
    }
    auto         mesh = Shapes::Plane(float(n), n);
    const auto   keep = single ? nullptr : mesh->MakeSnapshot();
    const Vertex v((n + 1) * (n / 2) + n / 2);
    const auto*  initial = &Position(*mesh, v);
    const auto   p       = *initial;
    auto         drag    = std::make_shared<Edit::OPExpandAndShrinkContext>(mesh);
    if (!Edit::OP(mesh).ExpandAndShrink(v, glm::vec3(p[0], p[1], p[2] - 1), drag, false)) {
        return 2;
    }

    /*
     * A clock read can exceed the legacy write time. Use one interval for all
     * repeated calls and retain their ordered output, including the parameter.
     */
    const auto first = Clock::now();
    drag->SetOffset(1.f / 64);
    const auto start = Clock::now();
    if (Position(*mesh, v)[2] != 1.f / 64) {
        return 3;
    }
    uint64_t digest = 14695981039346656037ULL;
    for (size_t i = 1; i <= kSteps; ++i) {
        const float offset = (i % 17 + 1) / 64.f;
        drag->SetOffset(offset);
        const float z = Position(*mesh, v)[2];
        if (z != offset || drag->Offset() != offset) {
            return 4;
        }
        digest = (digest ^ std::bit_cast<uint32_t>(z)) * 1099511628211ULL;
    }
    const auto finish = Clock::now();

    if (single && initial != &Position(*mesh, v)) {
        return 7;
    }
    const auto reference = keep ? keep : Shapes::Plane(float(n), n);
    for (size_t i = 0; i < (n + 1) * (n + 1); ++i) {
        const auto& original = Position(*reference, Vertex(i));
        const auto& now      = Position(*mesh, Vertex(i));
        const float height   = Vertex(i) == v ? drag->Offset() : 0;
        if (original[2] != 0 || now[2] != height || original[0] != now[0] ||
            original[1] != now[1]) {
            return 5;
        }
        for (int j = 0; j < 3; ++j) {
            digest = (digest ^ std::bit_cast<uint32_t>(float(now[j]))) * 1099511628211ULL;
        }
    }
#if !defined(TS_BENCH_LEGACY)
    const auto report = Doctor::Inspect(*mesh);
    if (!report.IsCleanSurface() || report.open_halfedges_.size() != 4 * n) {
        return 6;
    }
#endif
    std::printf(
        "%zu,%.6f,%.9f,%llu\n",
        n,
        std::chrono::duration<double, std::micro>(start - first).count(),
        std::chrono::duration<double, std::micro>(finish - start).count() / kSteps,
        static_cast<unsigned long long>(digest));
}
