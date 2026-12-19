/**
 * @file surface-operator-drag.cc
 * @brief Separates repeated absolute drag updates from setup and verifies each final state.
 */

#include "surface-operator-evidence.h"
#include "surface-state.h"
#include "surface-topology.h"

#if defined(TS_BENCH_HISTORY)
#include "surface-operator-rollback.h"
#endif

#if defined(TS_BENCH_COUNT_ALLOCATIONS)
#include "surface-operator-allocations.h"
#endif

#include <surface/embedded/shapes.h>
#include <surface/operator/operator.h>

#if !defined(TS_BENCH_LEGACY)
#include <surface/modifier/mirror-editor.h>
#endif

#include <array>
#include <chrono>
#include <cstdio>
#include <memory>
#include <string>

namespace {

using namespace XOS::TS;
using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;
using Clock = std::chrono::steady_clock;
using Model = std::shared_ptr<Mesh>;

/**
 * @brief Times the same context across alternating parameters. No history is held per frame.
 * @param mesh Active model with the initial edit already applied.
 * @param name Stable entry identifier.
 * @param update Applies an absolute displacement of either endpoint.
 */
void Drag(Model& mesh, const char* name, const auto& update) {
#if defined(TS_BENCH_HISTORY)
    RollbackCheck history(mesh);
#endif
    /*
     * Retain values rather than snapshots so later calls get ordinary unique position pages.
     * Odd batch sizes exercise both final states and stay above the clock resolution.
     */
    constexpr int              kBatch = 127;
    std::array<std::string, 2> endpoints;
    for (int side : {1, 0}) {
        update(side);
#if defined(TS_BENCH_HISTORY)
        CheckManifold(*mesh, 0, 2);
#else
        CheckTopology(*mesh, 0, 2);
#endif
        endpoints[side] = OperatorGeometry(*mesh);
    }
    RequireSurface(endpoints[0] != endpoints[1], "A drag stopped moving");
    for (int sample = 0; sample <= 31; ++sample) {
#if defined(TS_BENCH_HISTORY)
        for (int i = 1; i <= kBatch; ++i) {
            const int side = (i + sample) % 2;
            update(side);
            CheckManifold(*mesh, 0, 2);
            RequireSurface(OperatorGeometry(*mesh) == endpoints[side], "Incorrect drag frame");
        }
#else
        long long elapsed = 0;
        {
#if defined(TS_BENCH_COUNT_ALLOCATIONS)
            const AllocationProbe probe(name, kBatch);
#endif
            const auto start = Clock::now();
            for (int i = 1; i <= kBatch; ++i) {
                update((i + sample) % 2);
            }
            elapsed =
                std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
        }
        const auto& expected = endpoints[(sample + 1) % 2];
        RequireSurface(OperatorGeometry(*mesh) == expected, "An absolute drag accumulated error");
        if (sample) {
            std::printf("%s,%d,%d,%lld,%s\n", name, sample, kBatch, elapsed, expected.c_str());
        }
#endif
    }
#if defined(TS_BENCH_HISTORY)
    update(1);
    history.Verify(*mesh, name);
#endif
}

/**
 * @brief Replays the audit inputs for the seven previously slow context calls.
 */
void Measure() {
    using namespace DeformationOps;
    auto source = Shapes::Icosahedron();
    source->SetPosition(Vertex(0), source->GetPosition(Vertex(0)) * .75f);
    LabelSurface(*source, 58);
#if defined(TS_BENCH_HISTORY)
    AddHistoryAttributes(*source);
#endif
    const auto parent = SurfaceState(*source);
    const auto test   = [&]<class Context>(const char* name, const auto& start) {
        auto mesh    = source->MakeSnapshot();
        auto context = std::make_shared<Context>(mesh);
        OP   op(mesh);
        RequireSurface(start(op, context), "Failed to initialize drag");
        Drag(mesh, name, [&](int side) {
            const float value = side ? .15f : .05f;
            if constexpr (requires { context->SetOffset(value); }) {
                context->SetOffset(value);
            } else {
                context->SetPercentOffset(value);
            }
        });
        RequireSurface(SurfaceState(*source) == parent, "Modified the parent shape");
    };
    test.template operator()<OPCubizationContext>(
        "CubizationContext.SetPercentOffset",
        [](OP& op, auto& tool) { return op.Cubization(.05f, tool); });
    test.template operator()<OPSphericizeContext>(
        "SphericizeContext.SetPercentOffset",
        [](OP& op, auto& tool) { return op.Sphericize(.05f, tool); });
    test.template operator()<OPLaplaceSmoothingContext>(
        "LaplaceSmoothingContext.SetPercentOffset",
        [](OP& op, auto& tool) { return op.LaplaceSmoothing(.05f, tool); });
    test.template operator()<OPTaperContext>(
        "TaperContext.SetPercentOffset",
        [](OP& op, auto& tool) { return op.Taper(tool, Math3D::CoordinateDir::PZ, .05f); });
    test.template operator()<OPVertexNormalOffsetContext>(
        "NormalOffsetContext.SetOffset",
        [](OP& op, auto& tool) { return op.VertexNormalOffset(.05f, tool); });

    auto       disk = std::make_shared<Mesh>();
    const auto a    = disk->AddVertex(0, 0, 0);
    const auto b    = disk->AddVertex(1, 0, 0);
    const auto c    = disk->AddVertex(1, 1, 0);
    const auto d    = disk->AddVertex(0, 1, 0);
    RequireSurface(
        disk->AddTriangle(a, b, c).IsValid() && disk->AddTriangle(a, c, d).IsValid(),
        "Failed to create the open sheet");
#if defined(TS_BENCH_HISTORY)
    LabelSurface(*disk, 44);
    AddHistoryAttributes(*disk);
    RollbackCheck shell(disk);
#endif
    auto tool = std::make_shared<OPSubstantializeContext>(disk);
    RequireSurface(OP(disk).Substantialize(tool, .1f, .1f), "Failed to create shell");
    Drag(disk, "SubstantializeContext.SetFrontVerticesOffset", [&](int side) {
        tool->SetFrontVerticesOffset(side ? .2f : .1f);
    });
    Drag(disk, "SubstantializeContext.SetBackVerticesOffset", [&](int side) {
        tool->SetBackVerticesOffset(side ? .15f : .1f);
    });
#if defined(TS_BENCH_HISTORY)
    shell.Verify(*disk, "DeformationOps.Substantialize");
#endif
}

#if !defined(TS_BENCH_LEGACY)
/**
 * @brief Moves one shared seam point of an XY mirror. Setup and fresh reference are untimed.
 * @param width Control grid width in faces.
 * @param clipping Whether normal motion toward the mirror axes is constrained.
 */
void Reflect(unsigned width, bool clipping) {
    auto input = MakeSample(SampleKind::SHEET, width, width, false, 0);
    LabelSurface(*input, 44);
#if defined(TS_BENCH_HISTORY)
    AddHistoryAttributes(*input);
    RollbackCheck history(input);
#endif
    const auto parent = input->MakeSnapshot();
    Mirror     mirror;
    mirror.axes_     = {true, true, false};
    mirror.clipping_ = clipping;
    MirrorEditor drag(input, mirror);
    RequireSurface(drag.PrepareTransform(), "Mirror preparation failed");

    const std::array selection{Vertex(0)};
    glm::mat4        matrix(1.f);
    matrix[3] = {clipping ? .5f : 0.f, clipping ? -.5f : 0.f, .125f / width, 1.f};
    const auto name =
        std::string(clipping ? "XY.clip." : "XY.free.") + std::to_string(4 * width * width);
    const auto fresh = MirrorEditor(input, mirror).PreviewTransform(selection, matrix);
    RequireSurface(fresh && fresh->FacesCount() == 4 * width * width, "Welded output missing");
#if defined(TS_BENCH_HISTORY)
    const HistoryEvidence reference(*fresh);
    CheckManifold(*fresh, 1, 1);
#else
    CheckTopology(*fresh, 1, 1);
#endif
    const auto expected = SurfaceState(*fresh);
    const auto digest   = SurfaceDigest(expected);
    for (int sample = 0; sample <= 7; ++sample) {
        Model     output;
        long long elapsed = 0;
        {
#if defined(TS_BENCH_COUNT_ALLOCATIONS)
            const AllocationProbe probe(name, 1);
#endif
            const auto start = Clock::now();
            output           = drag.PreviewTransform(selection, matrix);
            elapsed =
                std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
        }
        RequireSurface(
            output && SurfaceState(*output) == expected && input->SharesStateWith(*parent),
            "Mirror changed input or differed from a fresh evaluation");
#if defined(TS_BENCH_HISTORY)
        reference.Verify(*output);
        CheckManifold(*input, 1, 1);
#endif
        if (sample) {
            std::printf(
                "%s,%d,1,%lld,%llu\n",
                name.c_str(),
                sample,
                elapsed,
                static_cast<unsigned long long>(digest));
        }
    }
#if defined(TS_BENCH_HISTORY)
    const auto original = drag.Preview();
    RequireSurface(bool(original), "No initial mirror preview");
    CheckManifold(*original, 1, 1);
    const HistoryEvidence display(*original);
    const HistoryEvidence control(*parent);
    RequireSurface(drag.Transform(selection, matrix), "Mirror commit failed");
    history.Verify(*input, name.c_str());
    const HistoryEvidence committed(*input);
    const auto            redo = input->MakeSnapshot();
    committed.Verify(*redo);
    *input = *parent;
    control.Verify(*input);
    const auto undone = drag.Preview();
    RequireSurface(bool(undone), "Missing display after mirror undo");
    display.Verify(*undone);
    *input = *redo;
    committed.Verify(*input);
    const auto restored = drag.Preview();
    RequireSurface(bool(restored), "Missing display after mirror redo");
    reference.Verify(*restored);
#endif
}
#endif

}

/**
 * @brief Prints one independently checked timing row per batch after warm-up.
 * @return Zero if no update or topology comparison failed.
 */
int main() {
    std::puts("entry,sample,batch,ns,state");
    Measure();
#if !defined(TS_BENCH_LEGACY)
    for (auto width : {16u, 64u, 160u}) {
        Reflect(width, true);
        Reflect(width, false);
    }
#endif
}
