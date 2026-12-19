/**
 * @file vertex-drag-perf.cc
 * @brief Measures first and repeated constrained edits on a fixed quad grid.
 */

#include <surface/doctor/doctor.h>
#include <surface/embedded/shapes.h>
#include <surface/operator/vertex-motion.h>
#include <surface/operator/vertex/op.h>
#include <surface/operator/vertex/op-expand-and-shrink-context.h>

#include <chrono>
#include <cstdio>
#include <random>
#include <string>
#include <string_view>

using namespace XOS::TS::Surface;

namespace {

/**
 * @brief Compares cached and fresh selection buffers with caller-owned undo and diagnostics.
 * @return Zero if all moves keep their incidence and Doctor independently finds the barrier.
 */
int VerifyFrames() {
    auto       live = Shapes::Plane(12, 12);
    const auto a    = live->AddVertex(Point(-7, -7, .5f));
    const auto b    = live->AddVertex(Point(7, -7, .5f));
    const auto c    = live->AddVertex(Point(7, 7, .5f));
    const auto d    = live->AddVertex(Point(-7, 7, .5f));
    live->AddQuad(a, b, c, d);
    auto                 rebuilt = live->MakeSnapshot();
    auto                 saved   = live->MakeSnapshot();
    Detail::VertexMotion cached(*live);
    std::mt19937         random(860231);
    size_t               touches = 0;
    constexpr size_t     kFrames = 10000;
    for (size_t i = 0; i < kFrames; ++i) {
        /*
         * Change the active fan every 40 frames. Resume from an old
         * snapshot in the middle of a gesture, including after a contact.
         */
        if (i % 263 == 0) {
            saved = live->MakeSnapshot();
        } else if (i % 263 == 139) {
            *live    = *saved;
            *rebuilt = *saved;
        }
        const auto   prior = live->MakeSnapshot();
        const Vertex v(13 * (1 + (i / 40) % 11) + 1 + (i / 440) % 11);
        auto         p = live->GetPosition(v);
        p[2]           = (int(random() % 129) - 32) / 128.f;
        cached.Reset();
        cached.Set(v, p);
        Detail::VertexMotion fresh(*rebuilt);
        fresh.Set(v, p);
        if (!cached.Apply() || !fresh.Apply() || !live->IsManifoldSurface()) {
            return 1;
        }
        const auto report  = Doctor::Inspect(*live);
        bool       crosses = false;
        for (auto vertex : live->Vertices()) {
            const auto expected = vertex == v ? p : prior->GetPosition(vertex);
            if (vertex.Index() < a.Index() && expected[2] >= .5f) {
                crosses = true;
            }
            if (ToGLM(live->GetPosition(vertex)) != ToGLM(expected) ||
                ToGLM(rebuilt->GetPosition(vertex)) != ToGLM(expected)) {
                return 1;
            }
        }
        if (!report.complete_ || !report.manifold_ || report.intersections_.empty() == crosses ||
            report.IsCleanSurface() == crosses) {
            return 1;
        }
        touches += crosses;
    }
    std::printf("%zu frames matched, %zu independently diagnosed contacts\n", kFrames, touches);
    return 0;
}

}

/**
 * @brief Times cold and warm movements, auditing every selected position outside timing.
 * @param argc Number of arguments.
 * @param argv Optional grid resolution and movement count, or --verify for the barrier test.
 * @return Nonzero when any step, input snapshot or output invariant is wrong.
 */
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--verify") {
        return VerifyFrames();
    }
    const size_t n     = argc > 1 ? std::stoul(argv[1]) : 256;
    const size_t steps = argc > 2 ? std::stoul(argv[2]) : 32;
    if (n < 4 || n > 2048 || !steps) {
        return 2;
    }
    auto         mesh  = Shapes::Plane(static_cast<float>(n), n);
    const auto   start = mesh->MakeSnapshot();
    const Vertex v((n + 1) * (n / 2) + n / 2);
    const auto   p    = ToGLM(mesh->GetPosition(v));
    auto         drag = std::make_shared<VertexOps::OPExpandAndShrinkContext>(mesh);
    if (!VertexOps::OP(mesh).ExpandAndShrink(v, p - glm::vec3(0, 0, 1), drag, false)) {
        return 1;
    }
    double cold = 0, warm = 0;
    for (size_t i = 0; i <= steps; ++i) {
        const float offset = (i % 17 + 1) / 64.f;
        const auto  before = std::chrono::steady_clock::now();
        drag->SetOffset(offset);
        const auto elapsed = std::chrono::steady_clock::now() - before;
        (i ? warm : cold) += std::chrono::duration<double, std::micro>(elapsed).count();
        if (drag->Offset() != offset ||
            ToGLM(mesh->GetPosition(v)) != p + glm::vec3(0, 0, offset)) {
            return 1;
        }
    }

    /*
     * Audit the whole perimeter, fan structure and the untouched slots.
     */
    const auto report = Doctor::Inspect(*mesh);
    if (!report.IsCleanSurface() || report.open_halfedges_.size() != 4 * n ||
        mesh->FacesCount() != start->FacesCount() || ToGLM(start->GetPosition(v)) != p) {
        return 1;
    }
    for (auto vertex : mesh->Vertices()) {
        if (vertex != v && ToGLM(mesh->GetPosition(vertex)) != ToGLM(start->GetPosition(vertex))) {
            return 1;
        }
    }
    std::printf("%zu,%zu,%.3f,%.3f\n", mesh->FacesCount(), steps, cold, warm / steps);
}
