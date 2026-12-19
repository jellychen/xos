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

#if defined(TS_BENCH_LEGACY)

/**
 * @brief Computes a separate expected state from Layer3D's unmodified geometry.
 * @param source Original labeled cube.
 * @param edited Completed Layer3D operation containing default labels on new elements.
 * @return Digest with only the known new labels inherited from their source elements.
 */
uint64_t InheritedState(const Mesh& source, const Mesh& edited) {
    auto copy     = edited.MakeSnapshot();
    auto vertices = copy->GetVertexProperty<uint32_t>("v:sample");
    auto sides    = copy->GetHalfedgeProperty<uint32_t>("h:sample");
    auto edges    = copy->GetEdgeProperty<uint32_t>("e:sample");
    auto faces    = copy->GetFaceProperty<uint32_t>("f:sample");
    auto inherit  = [](auto& column, auto target, auto from) {
        RequireSurface(!column[target] && column[from], "Unexpected original attribute");
        column.Set(target, column[from]);
    };

    /*
     * A face corner is attached to the end of its halfedge. The returning
     * top edge and the descending side both end over the previous corner.
     */
    for (auto previous : source.Halfedges(Face(0))) {
        const auto side = source.NextHalfedge(previous);
        const auto up   = edited.NextHalfedge(side);
        const auto back = edited.NextHalfedge(up);
        const auto down = edited.NextHalfedge(back);
        const auto cap  = edited.OppositeHalfedge(back);
        inherit(vertices, edited.ToVertex(up), source.ToVertex(side));
        inherit(edges, edited.GetEdge(cap), source.GetEdge(side));
        inherit(faces, edited.GetFace(side), source.GetFace(side));
        inherit(sides, up, side);
        inherit(sides, cap, side);
        inherit(sides, back, previous);
        inherit(sides, down, previous);
    }
    return SurfaceDigest(SurfaceState(*copy));
}

#endif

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
            const auto report = [&](const char* phase,
                                    unsigned    count,
                                    auto        duration,
                                    const auto& state,
                                    const Mesh& result) {
                const auto ns     = std::chrono::duration_cast<std::chrono::nanoseconds>(duration);
                const auto digest = SurfaceDigest(state);
#if defined(TS_BENCH_LEGACY)
                const auto expected = InheritedState(*source, result);
                RequireSurface(SurfaceState(result) == state, "Reference edit changed");
#else
                const auto expected = digest;
                (void)result;
#endif
                std::printf(
                    "%s.%s,%u,%u,%lld,%llu,%llu\n",
                    name,
                    phase,
                    sample,
                    count,
                    static_cast<long long>(ns.count()),
                    static_cast<unsigned long long>(digest),
                    static_cast<unsigned long long>(expected));
            };
            report("first", batch, first, reference, *models.front());
            report("drag", frames, drag, final, *models.back());
        }
    }
}

}

/**
 * @brief Emits batch durations and exact state digests after each measured phase.
 * @return Zero after verifying both tools.
 */
int main() {
    std::puts("entry,sample,batch,ns,digest,expected_digest");
    Measure<FaceOps::OPExtrudeContext>("Extrude");
    Measure<FaceOps::OPHauloutContext>("Inset");
    return 0;
}
