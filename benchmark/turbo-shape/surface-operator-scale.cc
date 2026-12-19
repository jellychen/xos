/**
 * @file surface-operator-scale.cc
 * @brief Measures topology edits on a labeled torus and verifies every result.
 */

#include "doctor-fixtures.h"
#include "surface-state.h"
#include "surface-topology.h"

#if defined(TS_BENCH_HISTORY)
#include "surface-operator-rollback.h"
#endif

#if defined(TS_BENCH_LEGACY)
#include <surface/operator/face/op_center_split_context.h>
#else
#include <surface/operator/face/op-center-split-context.h>
#include <surface/operator/face/weighted-subdivision.h>
#endif
#include <surface/operator/operator.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <exception>
#include <memory>
#include <string>
#include <string_view>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;
using Model = std::shared_ptr<Mesh>;

/**
 * @brief Runs a warm-up and the requested samples on independent COW branches.
 * @param trials Number of reported iterations per operation.
 * @param resolution Number of quads around each periodic direction.
 * @param localOnly Limit the run to the five local edits under comparison.
 */
void Run(unsigned trials, unsigned resolution, bool localOnly) {
    const size_t faceCount = resolution * resolution;
    auto         source    = MakeSample(SampleKind::TORUS, resolution, resolution, false, 42);
    LabelSurface(*source, 42);
#if defined(TS_BENCH_HISTORY)
    AddHistoryAttributes(*source);
    CheckManifold(*source, 0, 0);
#else
    CheckTopology(*source, 0, 0);
    const auto volume = Solids::Volume(*source);
#endif
    const auto original = SurfaceState(*source);
    const Face face(0);
    const auto side     = source->GetHalfedge(face);
    const auto edge     = source->GetEdge(side);
    const auto point    = source->ToVertex(side);
    const auto diagonal = source->ToVertex(source->NextHalfedge(source->NextHalfedge(side)));
    glm::mat4  translation(1);
    translation[3].z = .001f;

    std::puts("entry,sample,ns,vertices,edges,faces,digest");
    const auto measure =
        [&](const char* name, size_t vertices, size_t faces, int holes, const auto& operation) {
            using Clock = std::chrono::steady_clock;
            std::fprintf(stderr, "Checking %s\n", name);
            for (unsigned i = 0; i <= trials; ++i) {
                auto mesh = source->MakeSnapshot();
#if defined(TS_BENCH_HISTORY)
                RollbackCheck history(mesh);
#endif
                const auto start = Clock::now();
                const bool ok    = operation(mesh);
                const auto duration =
                    std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start);
                RequireSurface(ok, "Valid large edit rejected");
                RequireSurface(
                    mesh->VerticesCount() == vertices && mesh->FacesCount() == faces &&
                        mesh->EdgesCount() == vertices + faces + holes,
                    "Incorrect large edit counts");
#if defined(TS_BENCH_HISTORY)
                CheckManifold(*mesh, holes);
#else
                CheckTopology(*mesh, holes);
                const auto after = Solids::Volume(*mesh);
                RequireSurface(
                    holes || (after > .99 * volume && after < 1.01 * volume),
                    "Unexpected signed volume");
#endif
                const auto state = SurfaceState(*mesh);
                RequireSurface(
                    state != original && SurfaceState(*source) == original,
                    "Unchanged edit or shared write");
#if defined(TS_BENCH_HISTORY)
                history.Verify(*mesh, name);
#endif
                if (i) {
                    std::printf(
                        "%s,%u,%lld,%zu,%zu,%zu,%llu\n",
                        name,
                        i,
                        static_cast<long long>(duration.count()),
                        vertices,
                        mesh->EdgesCount(),
                        faces,
                        static_cast<unsigned long long>(SurfaceDigest(state)));
                }
            }
        };
    const auto full =
        [&](const char* name, size_t vertices, size_t faces, int holes, const auto& operation) {
            if (!localOnly) {
                measure(name, vertices, faces, holes, operation);
            }
        };

    full("VertexOps.Transform.2", faceCount, faceCount, 0, [&](Model& mesh) {
        return VertexOps::OP(mesh).Transform(&point, 1, translation);
    });
    full("EdgeOps.Transform", faceCount, faceCount, 0, [&](Model& mesh) {
        return EdgeOps::OP(mesh).Transform(&edge, 1, translation);
    });
    full("VertexOps.Connect", faceCount, faceCount + 1, 0, [&](Model& mesh) {
        return VertexOps::OP(mesh).Connect(point, diagonal).IsValid();
    });
    full("EdgeOps.CenterSplit.3", faceCount + 1, faceCount, 0, [&](Model& mesh) {
        return EdgeOps::OP(mesh).CenterSplit(edge).IsValid();
    });
    measure("FaceOps.CenterSplit.2", faceCount + 1, faceCount + 3, 0, [&](Model& mesh) {
        std::shared_ptr<FaceOps::OPCenterSplitContext> context;
        return FaceOps::OP(mesh).CenterSplit(face, context);
    });
    full("EdgeOps.RingCut", faceCount + resolution, faceCount + resolution, 0, [&](Model& mesh) {
        return EdgeOps::OP(mesh).RingCut(edge, nullptr).IsValid();
    });
    measure("EdgeOps.Dissolve.2", faceCount, faceCount - 1, 0, [&](Model& mesh) {
        return EdgeOps::OP(mesh).Dissolve(edge);
    });
    full("EdgeOps.Collapse", faceCount - 1, faceCount, 0, [&](Model& mesh) {
        return EdgeOps::OP(mesh).Collapse(side, nullptr);
    });
    measure("VertexOps.Delete.1", faceCount - 1, faceCount - 4, 1, [&](Model& mesh) {
        return VertexOps::OP(mesh).Delete(point);
    });
    measure("EdgeOps.Delete.1", faceCount, faceCount - 2, 1, [&](Model& mesh) {
        return EdgeOps::OP(mesh).Delete(edge);
    });
    measure("FaceOps.Delete.1", faceCount, faceCount - 1, 1, [&](Model& mesh) {
        return FaceOps::OP(mesh).Delete(face);
    });
    full("FaceOps.Inset", faceCount + 4, faceCount + 4, 0, [&](Model& mesh) {
        auto context = std::make_shared<FaceOps::OPHauloutContext>(mesh);
        if (!FaceOps::OP(mesh).Inset(&face, 1, false, context)) {
            return false;
        }
#if defined(TS_BENCH_HISTORY)
        CheckManifold(*mesh, 0, 0);
#endif
        return context->SetOffset(.001f);
    });
    full("FaceOps.Extrude.1", faceCount + 4, faceCount + 4, 0, [&](Model& mesh) {
        auto context = std::make_shared<FaceOps::OPExtrudeContext>(mesh);
        if (!FaceOps::OP(mesh).Extrude(&face, 1, context)) {
            return false;
        }
#if defined(TS_BENCH_HISTORY)
        CheckManifold(*mesh, 0, 0);
#endif
        return context->SetOffset(.001f);
    });
    full("FaceOps.Triangulate", faceCount, 2 * faceCount, 0, [](Model& mesh) {
        return FaceOps::OP(mesh).Triangulate();
    });
    full("EdgeOps.CenterSplit.1", 3 * faceCount, faceCount, 0, [](Model& mesh) {
        return EdgeOps::OP(mesh).CenterSplit();
    });
    full("FaceOps.CenterSplit.1", 2 * faceCount, 4 * faceCount, 0, [](Model& mesh) {
        return FaceOps::OP(mesh).CenterSplit(nullptr);
    });
    full("FaceOps.CoplanarSubdivision.1", 4 * faceCount, 4 * faceCount, 0, [](Model& mesh) {
        return FaceOps::OP(mesh).CoplanarSubdivision();
    });
    full("FaceOps.CatmullClark", 4 * faceCount, 4 * faceCount, 0, [](Model& mesh) {
        return FaceOps::OP(mesh).CatmullClark(1);
    });
#if !defined(TS_BENCH_LEGACY)
    full("WeightedSubdivision.Apply", 4 * faceCount, 4 * faceCount, 0, [](Model& mesh) {
        return FaceOps::WeightedSubdivision::Apply(*mesh);
    });
#endif
}

}

/**
 * @brief Writes one CSV row per checked edit, excluding parent setup and validation.
 * @param argc Argument count.
 * @param argv Optional trial count followed by --local and a torus resolution.
 * @return Nonzero if any result failed verification.
 */
int main(int argc, char** argv) {
    try {
        const auto count      = argc > 1 ? std::stoul(argv[1]) : 7;
        const bool local      = argc == 4 && std::string_view(argv[2]) == "--local";
        const auto resolution = local ? std::stoul(argv[3]) : 320;
        if ((argc > 2 && !local) || count > 1000 || resolution < 16 || resolution > 1024) {
            return 2;
        }
        Run(static_cast<unsigned>(count), static_cast<unsigned>(resolution), local);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
