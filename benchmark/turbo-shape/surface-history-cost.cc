/**
 * @file surface-history-cost.cc
 * @brief Measures a caller checkpoint, first ring edit and full restore on a full history.
 */

#include "surface-state.h"
#include "surface-topology.h"

#include <surface/operator/operator.h>

#if !defined(TS_BENCH_LEGACY)
#include <surface/history.h>
#endif

#include <chrono>
#include <cstdio>
#include <deque>
#include <memory>
#include <string_view>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;
using Clock = std::chrono::steady_clock;
using Model = std::shared_ptr<Mesh>;

constexpr size_t kCapacity = 8;

/**
 * @brief Uses identical caller-owned retention in both builds to isolate kernel costs.
 * @param mesh Labeled torus whose caller keeps the eight latest versions.
 * @param width Number of crossed quads.
 * @param save Saves a version and releases the oldest reference if necessary.
 * @param restore Restores the latest saved version in the same active object.
 */
void Measure(Model& mesh, unsigned width, const auto& save, const auto& restore) {
    const auto edge  = mesh->GetEdge(mesh->GetHalfedge(Face(0)));
    const auto label = [&](unsigned value) {
        mesh->GetVertexProperty<uint32_t>("v:sample").Set(Vertex(0), value);
    };
    for (unsigned slot = 0; slot < kCapacity; ++slot) {
        label(slot);
        save();
    }

    const auto ns = [](auto time) {
        return static_cast<long long>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(time).count());
    };
    for (unsigned sample = 0; sample <= 5; ++sample) {
        label(kCapacity + sample);
        const auto before = SurfaceState(*mesh);
        const auto start  = Clock::now();
        save();
        const auto saved  = Clock::now();
        const bool cut    = EdgeOps::OP(mesh).RingCut(edge, nullptr).IsValid();
        const auto edited = Clock::now();

        RequireSurface(cut && mesh->FacesCount() == width * (width + 1), "Ring edit failed");
        CheckManifold(*mesh, 0, 0);
        const auto changed = SurfaceDigest(SurfaceState(*mesh));

        const auto undo = Clock::now();
        const bool ok   = restore();
        const auto end  = Clock::now();
        RequireSurface(ok && SurfaceState(*mesh) == before, "Restore changed a slot or a label");
        CheckManifold(*mesh, 0, 0);
        if (sample) {
            std::printf(
                "%u,%u,%lld,%lld,%lld,%llu,%llu\n",
                width * width,
                sample,
                ns(saved - start),
                ns(edited - saved),
                ns(end - undo),
                static_cast<unsigned long long>(SurfaceDigest(before)),
                static_cast<unsigned long long>(changed));
        }
    }
}

/**
 * @brief Runs the same edits with explicit retention or the current managed history API.
 * @param width Edge count in each direction.
 * @param managed Use the optional bounded history implementation.
 */
void Run(unsigned width, bool managed) {
    auto mesh = MakeSample(SampleKind::TORUS, width, width, false, 42);
    LabelSurface(*mesh, 42);
    CheckManifold(*mesh, 0, 0);
#if !defined(TS_BENCH_LEGACY)
    if (managed) {
        History             history(mesh, kCapacity);
        History::SnapshotId id = 0;
        Measure(
            mesh,
            width,
            [&] { id = history.MakeSnapshot(); },
            [&] { return history.Rollback(id); });
        RequireSurface(history.SnapshotCount() == kCapacity, "Unexpected checkpoint count");
        return;
    }
#else
    RequireSurface(!managed, "Managed history is unavailable");
#endif
    std::deque<Model> checkpoints;
    Measure(
        mesh,
        width,
        [&] {
            checkpoints.push_back(mesh->MakeSnapshot());
            if (checkpoints.size() > kCapacity) {
                checkpoints.pop_front();
            }
        },
        [&] {
            *mesh = *checkpoints.back();
            return true;
        });
}

}

/**
 * @brief Prints matched per-phase timings and before/after digests.
 * @param argc Argument count including the program.
 * @param argv Optional --managed switch.
 * @return Zero when every case restored exactly.
 */
int main(int argc, char** argv) {
    const bool managed = argc == 2 && std::string_view(argv[1]) == "--managed";
    if (argc > 1 && !managed) {
        return 2;
    }
    std::puts("faces,sample,save_ns,edit_ns,restore_ns,before,edited");
    for (unsigned width : {32u, 320u}) {
        Run(width, managed);
    }
}
