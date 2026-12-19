/**
 * @file sculpter-perf.cc
 * @brief Measures cold preparation, interactive brush latency and COW restoration on closed tori.
 */

#include "surface-sample.h"

#include <sculpter/sculpter.h>

#include <algorithm>
#include <array>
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

/**
 * @brief Measures a complete pointer event at a distinct positive-octant torus hit.
 * @param session Indexed editor opened on the original torus.
 * @param mesh Live geometry shared with the caller.
 * @param columns Number of angular slots.
 * @param rows Number of tube slots.
 * @param count Number of consecutive frames per mode.
 */
void Interactive(
    Session&             session,
    const Surface::Mesh& mesh,
    unsigned             columns,
    unsigned             rows,
    unsigned             count) {
    const auto root = session.TakeSnapshot();
    session.SetHistoryLimit(4);
    std::puts("event,axes,samples,median_ms,p95_ms,max_ms,over_60hz,added_faces");
    const auto report =
        [&](const char* name, unsigned axes, std::vector<double>& times, size_t added) {
            std::sort(times.begin(), times.end());
            const auto over = std::count_if(
                times.begin(), times.end(), [](double ms) { return ms > 1000.0 / 60; });
            std::printf(
                "%s,%u,%zu,%.6f,%.6f,%.6f,%zu,%zu\n",
                name,
                axes,
                times.size(),
                times[times.size() / 2],
                times[(95 * times.size() + 99) / 100 - 1],
                times.back(),
                size_t(over),
                added);
            std::fflush(stdout);
        };

    /*
     * Keep all reflected centers away from seams. Each sample includes nearest
     * ray picking against the preceding preview, the deformation and a COW preview.
     */
    const auto pick = [&](unsigned i) {
        const auto       slot = (rows / 8) * columns + columns / 8 + (3 * i) % (columns / 4);
        const auto&      p    = mesh.GetPosition(Surface::Vertex(slot));
        const glm::dvec3 point(p[0], p[1], p[2]);
        const auto       center = 3.0 * glm::normalize(glm::dvec3(p[0], p[1], 0));
        const auto       normal = glm::normalize(point - center);
        const auto       hit    = session.Raycast(point + .25 * normal, -normal);
        RequireSurface(hit.has_value(), "Ray missed an indexed brush sample");
        return Sample{hit->point_, hit->normal_};
    };
    for (unsigned axes = 0; axes <= 7; ++axes) {
        Brush brush(Tool::DRAW, .12);
        brush.strength_ = .04;
        brush.mirror_   = {bool(axes & 1), bool(axes & 2), bool(axes & 4)};
        brush.invert_   = (axes == 7);
        RequireSurface(session.BeginStroke(brush), "Cannot start mirrored stroke");
        std::vector<double> frames, rays;
        for (unsigned i = 0; i < count; ++i) {
            const auto   begin   = Clock::now();
            const auto   sample  = pick(i);
            const double rayTime = Elapsed(begin);
            RequireSurface(session.Dab(sample), "Reflected deformation failed");
            const auto preview = session.Preview();
            frames.push_back(Elapsed(begin));
            rays.push_back(rayTime);
            RequireSurface(
                preview && preview->FacesCount() == mesh.FacesCount(),
                "Missing interactive preview");
        }
        RequireSurface(session.EndStroke(), "Unable to commit mirror series");
        report("ray", axes, rays, 0);
        report("ray_draw_preview", axes, frames, 0);
        RequireSurface(session.Rollback(root), "Mirror series rollback failed");
    }

    /*
     * Time separately committed adaptive strokes, including history and a fresh
     * query. A checkpoint between samples prevents a stale spatial cache from passing.
     */
    for (unsigned axes : {0u, 7u}) {
        Brush brush(Tool::DRAW, .022);
        brush.dynamic_topology_ = true;
        brush.detail_           = .0095;
        brush.strength_         = .025;
        brush.mirror_           = glm::bvec3(axes != 0);
        std::vector<double> frames;
        const auto          start = mesh.FacesCount();
        for (unsigned i = 0; i < count; ++i) {
            const auto before = session.TakeSnapshot();
            const auto begin  = Clock::now();
            const auto sample = pick(i);
            RequireSurface(session.Apply(brush, sample), "Adaptive stroke rejected");
            frames.push_back(Elapsed(begin));
            RequireSurface(before.IsValid() && session.UndoCount() <= 4, "Lost history bound");
        }
        RequireSurface(
            mesh.FacesCount() > start && mesh.IsManifoldSurface(true),
            "Adaptive strokes did not produce a refined solid");
        report("ray_refine_draw_commit", axes, frames, mesh.FacesCount() - start);
        RequireSurface(session.Rollback(root), "Adaptive rollback failed");
    }

    /*
     * Measure full resampled strokes independently of interactive pointer events.
     */
    Brush brush(Tool::DRAW, .04);
    brush.strength_ = .025;
    brush.mirror_   = {true, true, true};
    std::vector<double> strokes;
    for (unsigned i = 0; i < count; ++i) {
        const std::array path{pick(i), pick(i + 1)};
        const auto       begin = Clock::now();
        RequireSurface(session.ApplyStroke(brush, path), "Resampled branch rejected");
        strokes.push_back(Elapsed(begin));
    }
    report("resampled_stroke", 7, strokes, 0);
    RequireSurface(session.Rollback(root), "Batched stroke rollback failed");
}

}

/**
 * @brief Exercises ten million real triangular faces at 2500 by 2000 grid cells.
 * @param argc Argument count including the executable.
 * @param argv Optional columns, rows, sample count and --interactive for the large fixture.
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
    if (argc > 4 && std::string(argv[4]) == "--interactive") {
        RequireSurface(columns == 2500 && rows == 2000, "Expected the ten-million-face fixture");
        Interactive(session, *mesh, columns, rows, count);
        RequireSurface(mesh->SharesStateWith(*root), "Interactive history changed the source");
    }
}
