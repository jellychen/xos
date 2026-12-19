/**
 * @file surface-operator-cow.cc
 * @brief Separates caller snapshot time and local edit time on shared and detached storage.
 */

#include "surface-state.h"
#include "surface-topology.h"

#include <surface/operator/operator.h>

#include <chrono>
#include <cstdio>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;

/**
 * @brief Uses the same labeled torus and selected slots as the independent scale comparison.
 */
void Measure() {
    using Clock = std::chrono::steady_clock;
    auto source = MakeSample(SampleKind::TORUS, 320, 320, false, 42);
    LabelSurface(*source, 42);
    const auto original = SurfaceState(*source);
    const Face face(0);
    const auto side  = source->GetHalfedge(face);
    const auto edge  = source->GetEdge(side);
    const auto point = source->ToVertex(side);
    glm::mat4  translation(1);
    translation[3].z = .001f;

    const auto ns = [](auto time) {
        return static_cast<long long>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(time).count());
    };
    const auto record = [&](const char* name, int holes, const auto& operate) {
        for (int sample = 0; sample <= 5; ++sample) {
            for (int pass = 0; pass < 2; ++pass) {
                const bool separate = (pass + sample) % 2;
                const auto start    = Clock::now();
                auto       mesh     = source->MakeSnapshot();
                const auto fork     = Clock::now();
                if (separate) {
                    mesh->MakeIndependent();
                }
                const auto begin = separate ? Clock::now() : fork;
                const bool ok    = operate(mesh);
                const auto end   = Clock::now();
                RequireSurface(ok, "Operation rejected");
                CheckTopology(*mesh, holes);
                const auto result = SurfaceDigest(SurfaceState(*mesh));
                RequireSurface(SurfaceState(*source) == original, "Wrote to the source version");
                if (sample) {
                    std::printf(
                        "%s,%d,%d,%lld,%lld,%lld,%llu\n",
                        name,
                        sample,
                        int(separate),
                        ns(fork - start),
                        ns(begin - fork),
                        ns(end - begin),
                        static_cast<unsigned long long>(result));
                }
            }
        }
    };
    record("VertexOps.Transform.2", 0, [&](auto& mesh) {
        return VertexOps::OP(mesh).Transform(&point, 1, translation);
    });
    record("EdgeOps.Transform", 0, [&](auto& mesh) {
        return EdgeOps::OP(mesh).Transform(&edge, 1, translation);
    });
    record("EdgeOps.Dissolve.2", 0, [&](auto& mesh) { return EdgeOps::OP(mesh).Dissolve(edge); });
    record("EdgeOps.Delete.1", 1, [&](auto& mesh) { return EdgeOps::OP(mesh).Delete(edge); });
    record("FaceOps.Delete.1", 1, [&](auto& mesh) { return FaceOps::OP(mesh).Delete(face); });
}

}

/**
 * @brief Records nanoseconds for each phase and an audited state digest.
 * @return Zero for valid operations on both input layouts.
 */
int main() {
    std::puts("entry,sample,detached,snapshot_ns,prepare_ns,edit_ns,digest");
    Measure();
    return 0;
}
