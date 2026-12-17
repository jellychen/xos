/**
 * @file sculpter-perf.cc
 * @brief Measures cold preparation, interactive brush latency and COW restoration on closed tori.
 */

#include "surface-sample.h"

#include <sculpter/sculpter.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

namespace {

using namespace XOS::TS;
using namespace XOS::TS::Sculpter;
using namespace XOS::TS::Test;
using Clock = std::chrono::steady_clock;

/**
 * @brief Measures elapsed wall time including synchronization and version publication.
 * @param begin Timestamp before the operation.
 * @return Elapsed milliseconds.
 */
double Elapsed(Clock::time_point begin) {
    return std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
}

/**
 * @brief Reports individual operation timings in execution order.
 * @param name Operation name.
 * @param begin Start of the timed interval.
 */
void Report(const char* name, Clock::time_point begin) {
    std::printf("%s_ms,%.6f\n", name, Elapsed(begin));
    std::fflush(stdout);
}

/**
 * @brief Measures successful strokes at deterministic positions traversing the outside ring.
 * @param session Session with a retained spatial index.
 * @param mesh Live geometry for picking the next center.
 * @param tool Preset under test.
 * @param radius Model-space radius.
 * @param count Number of samples.
 * @param mirror Reflect across the X plane.
 * @param width Vertex count around the torus.
 * @param batch Whether to commit all samples in a single stroke.
 */
void Measure(
    Session&             session,
    const Surface::Mesh& mesh,
    Tool                 tool,
    double               radius,
    unsigned             count,
    bool                 mirror,
    unsigned             width,
    bool                 batch) {
    Brush brush(tool, radius);
    brush.strength_ = tool == Tool::SMOOTH ? 0.35 : 0.08;
    brush.mirror_.x = mirror;
    std::vector<double> times;
    times.reserve(count);
    if (batch) {
        RequireSurface(session.BeginStroke(brush), "Cannot start batched stroke");
    }
    for (unsigned i = 0; i < count; ++i) {
        const auto   vertex = Surface::Vertex((i * 3u + 17u) % width);
        const auto&  p      = mesh.GetPosition(vertex);
        const Sample hit{
            {p[0], p[1], p[2]}
        };
        const auto begin = Clock::now();
        const bool ok    = batch ? session.Dab(hit) : session.Apply(brush, hit);
        times.push_back(Elapsed(begin));
        RequireSurface(ok, "A timed stroke was rejected");
    }
    if (batch) {
        RequireSurface(session.EndStroke(), "Batched stroke failed");
    }
    std::sort(times.begin(), times.end());
    const auto   name = Presets()[static_cast<size_t>(tool)].name_;
    const size_t p95  = (times.size() * 95 + 99) / 100 - 1;
    std::printf(
        "%.*s,%.4f,%u,%d,%d,%.6f,%.6f,%.6f\n",
        int(name.size()),
        name.data(),
        radius,
        count,
        mirror,
        batch,
        times[count / 2],
        times[p95],
        times.back());
    std::fflush(stdout);
}

}

/**
 * @brief Exercises ten million real triangular faces at 2500 by 2000 grid cells.
 * @param argc Argument count including the executable.
 * @param argv Optional columns, rows and sample count.
 * @return Zero after verifying both the sculpted and original closed surfaces.
 */
int main(int argc, char** argv) {
    const unsigned columns = argc > 1 ? std::stoul(argv[1]) : 512;
    const unsigned rows    = argc > 2 ? std::stoul(argv[2]) : 256;
    const unsigned count   = argc > 3 ? std::stoul(argv[3]) : 100;
    RequireSurface(count >= 4, "At least four samples required");

    auto begin = Clock::now();
    auto mesh  = MakeSample(SampleKind::TORUS, columns, rows, true, 0);
    std::printf(
        "vertices,%zu,faces,%zu,edges,%zu\n",
        size_t(mesh->VerticesCount()),
        size_t(mesh->FacesCount()),
        size_t(mesh->EdgesCount()));
    Report("generate", begin);
    const auto root = mesh->MakeSnapshot();
    begin           = Clock::now();
    Session session(mesh);
    Report("open_and_index", begin);
    const auto baseline = session.TakeSnapshot();
    Brush      brush(Tool::DRAW, 0.04);
    brush.strength_ = 0.08;
    const Sample hit{
        {4.0, 0.0, 0.0}
    };
    begin = Clock::now();
    RequireSurface(session.Apply(brush, hit), "Cold stroke rejected");
    Report("first_draw", begin);

    std::puts("tool,radius,samples,mirror,batch,median_ms,p95_ms,max_ms");
    Measure(session, *mesh, Tool::DRAW, 0.04, count, false, columns, true);
    Measure(session, *mesh, Tool::DRAW, 0.12, count, false, columns, true);
    Measure(session, *mesh, Tool::INFLATE, 0.12, count, true, columns, true);
    Measure(session, *mesh, Tool::SMOOTH, 0.12, count, false, columns, true);
    Measure(session, *mesh, Tool::DRAW, 0.28, count, false, columns, true);
    Measure(session, *mesh, Tool::DRAW, 0.04, count, false, columns, false);

    const auto last = mesh->MakeSnapshot();
    begin           = Clock::now();
    RequireSurface(session.Undo(), "Undo failed");
    Report("undo", begin);
    begin = Clock::now();
    RequireSurface(session.Redo() && mesh->SharesStateWith(*last), "Redo diverged");
    Report("redo", begin);
    begin = Clock::now();
    RequireSurface(session.Apply(brush, hit), "First stroke after history change failed");
    Report("draw_after_redo", begin);
    begin = Clock::now();
    RequireSurface(mesh->IsManifoldSurface(true), "Invalid sculpted solid");
    Report("audit", begin);
    begin = Clock::now();
    RequireSurface(
        session.Rollback(baseline) && mesh->SharesStateWith(*root), "Explicit rollback lost data");
    Report("rollback", begin);
    std::puts("closed_and_rollback_verified,1");
}
