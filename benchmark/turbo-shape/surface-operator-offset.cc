/**
 * @file surface-operator-offset.cc
 * @brief Compares the first complete face edit with subsequent displacements of the same selection.
 */

#include "doctor-fixtures.h"
#include "surface-state.h"
#include "surface-topology.h"

#include <surface/operator/operator.h>

#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <type_traits>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;

using Model = std::shared_ptr<Mesh>;
using Clock = std::chrono::steady_clock;

/**
 * @brief Runs independent edits on labeled unit cubes and checks every resulting branch.
 * @tparam Context Extrusion or inset tool.
 * @param name Operation identifier shared by the two builds.
 */
template <class Context>
void Measure(const char* name) {
    constexpr bool     extrusion = std::is_same_v<Context, FaceOps::OPExtrudeContext>;
    constexpr unsigned batch     = 32;
    constexpr unsigned frames    = 257;
    const auto         source    = std::make_shared<Mesh>();
    Solids::Box(*source);
    LabelSurface(*source, 37);
    const auto original = SurfaceState(*source);
    const Face face(0);
    const auto check = [](const Mesh& mesh, float offset) {
        CheckTopology(mesh, 0, 2);
        const double volume = extrusion ? 1.0 + offset : 1.0;
        RequireSurface(
            mesh.FacesCount() == 10 && mesh.EdgesCount() == 20 && mesh.VerticesCount() == 12 &&
                std::abs(Solids::Volume(mesh) - volume) < 1e-6,
            "Incorrect offset topology or volume");
    };
    for (unsigned sample = 0; sample <= 31; ++sample) {
        std::array<Model, batch>                    models;
        std::array<std::shared_ptr<Context>, batch> tools;
        for (auto& mesh : models) {
            mesh = source->MakeSnapshot();
        }
        bool       ok    = true;
        const auto begin = Clock::now();
        for (unsigned i = 0; i < batch; ++i) {
            auto& tool = tools[i];
            tool       = std::make_shared<Context>(models[i]);
            FaceOps::OP edit(models[i]);
            if constexpr (extrusion) {
                ok &= edit.Extrude(&face, 1, tool);
            } else {
                ok &= edit.Inset(&face, 1, false, tool);
            }
            ok &= tool->SetOffset(.0625f);
        }
        const auto first = Clock::now() - begin;
        RequireSurface(ok, "First displacement failed");
        const auto reference = SurfaceState(*models.front());
        for (const auto& mesh : models) {
            check(*mesh, .0625f);
            RequireSurface(SurfaceState(*mesh) == reference, "Inconsistent first edit");
        }

        /*
         * Keep this tool alive. The odd frame count gives a distinct final position.
         */
        auto&      tool   = *tools.back();
        const auto resume = Clock::now();
        for (unsigned frame = 0; frame < frames; ++frame) {
            ok &= tool.SetOffset(frame % 2 ? .0625f : .125f);
        }
        const auto drag  = Clock::now() - resume;
        const auto final = SurfaceState(*models.back());
        check(*models.back(), .125f);
        RequireSurface(
            ok && reference != final && SurfaceState(*source) == original &&
                SurfaceState(*models.front()) == reference,
            "Drag failed or modified another branch");
        if (sample) {
            const auto report =
                [&](const char* phase, unsigned count, auto duration, const auto& state) {
                    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(duration);
                    std::printf(
                        "%s.%s,%u,%u,%lld,%llu\n",
                        name,
                        phase,
                        sample,
                        count,
                        static_cast<long long>(ns.count()),
                        static_cast<unsigned long long>(SurfaceDigest(state)));
                };
            report("first", batch, first, reference);
            report("drag", frames, drag, final);
        }
    }
}

}

/**
 * @brief Emits batch durations and exact state digests after each measured phase.
 * @return Zero after verifying both tools.
 */
int main() {
    std::puts("entry,sample,batch,ns,digest");
    Measure<FaceOps::OPExtrudeContext>("Extrude");
    Measure<FaceOps::OPHauloutContext>("Inset");
    return 0;
}
