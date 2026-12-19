/**
 * @file surface-operator-ring.cc
 * @brief Compares closed strips of varying lengths and traversal directions at fixed mesh size.
 */

#if defined(TS_BENCH_COUNT_ALLOCATIONS)
#include "surface-operator-allocations.h"
#endif
#include "surface-state.h"
#include "surface-topology.h"

#include <surface/operator/operator.h>

#include <chrono>
#include <cstdio>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;

/**
 * @brief Cuts a tagged torus from a retained parent and checks all links outside the clock.
 * @param length Number of original faces crossed by the ring.
 * @param strided Cross rows of the mesh instead of advancing within one row.
 */
void Measure(unsigned length, bool strided) {
    using Clock              = std::chrono::steady_clock;
    constexpr unsigned faces = 102400;
    const unsigned     width = strided ? faces / length : length;
    auto               mesh  = MakeSample(SampleKind::TORUS, width, faces / width, false, 42);
    LabelSurface(*mesh, 42);
    CheckTopology(*mesh, 0, 0);
    const auto parent = SurfaceState(*mesh);
    const auto first  = mesh->GetHalfedge(Face(0));
    const auto edge   = mesh->GetEdge(strided ? mesh->NextHalfedge(first) : first);
#if defined(TS_BENCH_COUNT_ALLOCATIONS)
    constexpr unsigned trials = 1;
#else
    constexpr unsigned trials = 5;
#endif
    for (unsigned i = 0; i <= trials; ++i) {
        auto      edit  = mesh->MakeSnapshot();
        size_t    count = 0, bytes = 0;
        long long ns = 0;
#if defined(TS_BENCH_COUNT_ALLOCATIONS)
        requests = requestedBytes = 0;
#else
        const auto start = Clock::now();
#endif
        const auto result = EdgeOps::OP(edit).RingCut(edge, nullptr);
#if defined(TS_BENCH_COUNT_ALLOCATIONS)
        count = requests;
        bytes = requestedBytes;
#else
        ns = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
#endif
        RequireSurface(
            result.IsValid() && edit->VerticesCount() == faces + length &&
                edit->EdgesCount() == 2 * (faces + length) && edit->FacesCount() == faces + length,
            "Cut did not follow the expected strip");
        CheckTopology(*edit, 0, 0);
        const auto state = SurfaceState(*edit);
        RequireSurface(SurfaceState(*mesh) == parent, "Ring cut mutated its parent");
        if (i) {
            std::printf(
                "%u,%d,%u,%lld,%zu,%zu,%llu,%llu\n",
                length,
                int(strided),
                i,
                ns,
                count,
                bytes,
                static_cast<unsigned long long>(SurfaceDigest(parent)),
                static_cast<unsigned long long>(SurfaceDigest(state)));
        }
    }
}

}

/**
 * @brief Keeps the face count fixed and traverses two perpendicular families of strips.
 * @return Zero if all edits preserve the closed manifold and retained input.
 */
int main() {
    std::puts("length,strided,sample,ns,requests,bytes,parent,digest");
    for (unsigned length : {4u, 32u, 128u, 320u}) {
        Measure(length, false);
        Measure(length, true);
    }
    return 0;
}
