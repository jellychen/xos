/**
 * @file solid-sheet-cut-compare.cc
 * @brief Replays bounded sheet imprints using independent SMLib and held sheet construction.
 */

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <SmAxis2Placement.h>
#include <SmBSplineCurve.h>
#include <SmBrep.h>
#include <SmEdge.h>
#include <SmEdgeuse.h>
#include <SmFace.h>
#include <SmFaceuse.h>
#include <SmLoop.h>
#include <SmLoopuse.h>
#include <SmMerge.h>
#include <SmRegion.h>
#include <SmShape.h>
#include <SmSolutionArray.h>
#include <SmTopologySolver.h>
#include <SmVertex.h>
#include <SmVertexuse.h>
#else
#include <solid/held/held-kernel.h>
#endif

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <iostream>
#include <memory>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {
using Point = std::array<double, 3>;
using Ring  = std::vector<Point>;
using Clock = std::chrono::steady_clock;

/**
 * @brief Refuses to compare a malformed replay.
 * @param ok Condition required of the fixture.
 */
void Require(bool ok) {
    if (!ok) {
        throw std::runtime_error("bounded sheet replay");
    }
}

/**
 * @brief Emits raw binary64 components in coordinate order.
 * @param point Position on the support or boundary.
 */
void Emit(const Point& point) {
    for (double x : point) {
        std::cout << ' ' << std::bit_cast<std::uint64_t>(x);
    }
}

#ifdef TS_REFERENCE_SMLIB
/**
 * @brief Reads a face loop in upward traversal order.
 * @param loop Directed boundary.
 * @return World corners without a repeated endpoint.
 */
Ring Corners(SmLoopuse& loop) {
    SmTArray<SmEdgeuse*> edges;
    loop.GetEdgeuses(edges);
    Ring points;
    for (auto* edge : edges) {
        const auto p = edge->GetVertexuse()->GetVertex()->GetPoint();
        points.push_back({p.x, p.y, p.z});
    }
    return points;
}
#else
using namespace XOS::TS::Solid;

/**
 * @brief Adapts a replay coordinate to the held kernel.
 * @param point Cartesian input.
 * @return Unchanged components.
 */
glm::dvec3 Vector(Point point) {
    return {point[0], point[1], point[2]};
}
#endif

using Outline = std::vector<Ring>;
using Parts   = std::vector<Outline>;

#ifdef TS_REFERENCE_SMLIB
/**
 * @brief Constructs an independent target or cutter in the shared reference context.
 * @param context Local object arena.
 * @param rings Ordered exterior and holes.
 * @return Owned BRep with one open face.
 */
std::unique_ptr<SmBrep> Make(SmContext& context, const Outline& rings) {
    std::unique_ptr<SmBrep> body(new (context) SmBrep());
    SmTArray<SmCurve*>      edges;
    for (const auto& ring : rings) {
        for (std::size_t i = 0; i < ring.size(); ++i) {
            const auto      a = ring[i], b = ring[(i + 1) % ring.size()];
            SmBSplineCurve* curve = nullptr;
            Require(
                SmBSplineCurve::CreateLineSegment(
                    context, 3, SmPoint3d(a[0], a[1], a[2]), SmPoint3d(b[0], b[1], b[2]), curve) ==
                SM_SUCCESS);
            edges.Add(curve);
        }
    }
    SmTArray<SmFace*> faces;

    Require(
        body->CreatePlanarFacesWith3DCurves(body->GetInfiniteRegion(), edges, .01, faces) ==
            SM_SUCCESS &&
        faces.GetSize() == 1);
    return body;
}

/**
 * @brief Applies the SolidCore region rule to actual SMLib bounded-face minima.
 * @param faces Imprinted reference faces.
 * @param picks World probes for a single trim.
 * @param tolerance Model coincidence tolerance from the reference body.
 * @param keep Output face selection mask.
 * @return False on a miss, ambiguity or solver failure.
 */
bool Select(
    SmTArray<SmFace*>&     faces,
    std::span<const Point> picks,
    double                 tolerance,
    std::vector<bool>&     keep) {
    if (faces.GetSize() < 2 || picks.empty()) {
        return false;
    }
    for (const auto& p : picks) {
        double   best = SM_BIG_DOUBLE, second = SM_BIG_DOUBLE;
        unsigned id = 0;
        for (unsigned i = 0; i < faces.GetSize(); ++i) {
            SmTArray<SmBrep*>   bodies;
            SmTArray<SmFace*>   one;
            SmTArray<SmEdge*>   edges;
            SmTArray<SmVertex*> vertices;
            one.Add(faces[i]);
            SmShape shape(bodies, one, edges, vertices);
            shape.SetContext(faces[i]->GetContext());
            SmSolutionArray solutions;
            if (SmTopologySolver::ShapePointSolve(
                    &shape,
                    SmPoint3d(p[0], p[1], p[2]),
                    SM_SO_MINIMIZE,
                    SM_SR_SINGLE,
                    tolerance,
                    SM_BIG_DOUBLE,
                    nullptr,
                    solutions) != SM_SUCCESS ||
                solutions.GetSize() == 0) {
                return false;
            }
            const auto distance = solutions[0].m_vStart.m_dSolutionValue;
            if (!std::isfinite(distance)) {
                return false;
            }
            if (distance < best) {
                second = best;
                best   = distance;
                id     = i;
            } else {
                second = std::min(second, distance);
            }
        }
        if (second - best <= tolerance) {
            return false;
        }
        keep[id] = true;
    }
    return true;
}

/**
 * @brief Runs the original merge and optional face queries without extending the cutter.
 * @param context Reference object arena.
 * @param target Source polygon.
 * @param cutter Finite tool.
 * @param picks Optional world points identifying the retained regions.
 * @param parts Raw directed loops from the surviving reference faces.
 * @param elapsed Time spent inside the original calls and selection.
 * @return False for refusal, including a selection on a shared edge.
 */
bool ReferenceCut(
    SmContext&             context,
    const Outline&         target,
    const Outline&         cutter,
    std::span<const Point> picks,
    Parts&                 parts,
    Clock::duration&       elapsed) {
    auto           body = Make(context, target);
    auto           tool = Make(context, cutter);
    SmMergeOptions options(false, false, false, false, true);
    SmBrep*        output = nullptr;
    const auto     start  = Clock::now();
    SmMerge        merge(context, body.get(), tool.get(), body->GetTolerance(), 0., &options);
    const auto     status = merge.NonManifoldBoolean(SM_BO_IMPRINT, output);
    const auto     stop   = Clock::now();
    elapsed += stop - start;
    if (status != SM_SUCCESS || !output) {
        return false;
    }
    Require(output == body.get());
    SmTArray<SmFace*> faces;
    output->GetFaces(faces);
    std::vector<bool> keep(faces.GetSize(), picks.empty());
    if (!picks.empty()) {
        const auto begin = Clock::now();
        const bool ok    = Select(faces, picks, output->GetTolerance(), keep);
        elapsed += Clock::now() - begin;
        if (!ok) {
            return false;
        }
    }
    for (unsigned i = 0; i < faces.GetSize(); ++i) {
        if (!keep[i]) {
            continue;
        }
        auto&                part = parts.emplace_back();
        SmTArray<SmLoopuse*> loops;
        faces[i]->GetUpwardFaceuse()->GetLoopuses(loops);
        for (auto* loop : loops) {
            part.push_back(Corners(*loop));
        }
    }
    return true;
}
#else
/**
 * @brief Constructs an immutable target or cutter from the same world points.
 * @param rings Ordered exterior and holes.
 * @return Planar sheet with exactly one face.
 */
PlanarSheet Make(const Outline& rings) {
    std::vector<PlacedSegment> edges;
    for (const auto& ring : rings) {
        for (std::size_t i = 0; i < ring.size(); ++i) {
            edges.emplace_back(SpatialLine{Vector(ring[i]), Vector(ring[(i + 1) % ring.size()])});
        }
    }

    auto sheet = HeldKernel::PlanarFaces(edges);
    Require(sheet && sheet->Incidence().Faces().Ids().size() == 1);
    return std::move(*sheet);
}
#endif

/**
 * @brief Runs a single imprint without including input construction or serialization in timing.
 * @param target Outline being split.
 * @param cutter Bounded cutting sheet.
 * @param mode Optional held region or mutual selection.
 * @param picks World probes in input order.
 */
void Run(const Outline& target, const Outline& cutter, std::string_view mode, const Ring& picks) {
    Parts result;
#ifdef TS_REFERENCE_SMLIB
    SmContext       context;
    Clock::duration elapsed{};
    bool            ok = false;
    if (mode == "--mutual") {
        Require(picks.size() == 2);
        ok = ReferenceCut(context, target, cutter, {&picks[0], 1}, result, elapsed) &&
             ReferenceCut(context, cutter, target, {&picks[1], 1}, result, elapsed);
    } else {
        ok = ReferenceCut(context, target, cutter, picks, result, elapsed);
    }
    if (!ok) {
        result.clear();
    }
#else
    const auto                              body  = Make(target);
    const auto                              tool  = Make(cutter);
    const auto                              start = Clock::now();
    std::optional<std::vector<PlanarSheet>> split;
    if (mode == "--trim") {
        std::vector<glm::dvec3> points;
        for (const auto& p : picks) {
            points.push_back(Vector(p));
        }
        split = HeldKernel::TrimKeep(body, tool, points);
    } else if (mode == "--mutual") {
        Require(picks.size() == 2);
        if (auto pair = HeldKernel::MutualTrim(body, tool, Vector(picks[0]), Vector(picks[1]))) {
            auto& parts = split.emplace();
            parts.push_back(std::move(pair->first));
            parts.push_back(std::move(pair->second));
        }
    } else {
        Require(mode.empty());
        split = HeldKernel::SplitSheetWhereItCuts(body, tool);
    }
    const auto elapsed = Clock::now() - start;
    const bool ok      = split.has_value();
    if (ok) {
        for (const auto& sheet : *split) {
            auto&       part = result.emplace_back();
            const auto& top  = sheet.Incidence();
            Require(top.CheckStructure() && top.IsSheet() && top.Faces().Ids().size() == 1);
            const auto loops = top.FaceLoops(0).value();
            for (const auto& loop : loops) {
                auto& ring = part.emplace_back();
                for (const auto& [edge, forward] : std::get<0>(loop)) {
                    const auto vertex = top.EdgeVertices(edge).value()[forward ? 0 : 1];
                    const auto p      = sheet.VertexPoint(vertex).value();
                    ring.push_back({p.x, p.y, p.z});
                }
            }
        }
    }
#endif
    std::cout << std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count() << ' ' << ok
              << ' ' << result.size();
    for (const auto& part : result) {
        std::cout << ' ' << part.size();
        for (const auto& ring : part) {
            std::cout << ' ' << ring.size();
            for (const auto& p : ring) {
                Emit(p);
            }
        }
    }
    std::cout << '\n';
}
}

/**
 * @brief Replays a stream of pairs of bounded polygons.
 * @param argc Number of arguments.
 * @param argv Optional --trim or --mutual selector.
 * @return Zero for a complete run.
 */
int main(int argc, char** argv) {
    const std::string_view mode = argc == 2 ? argv[1] : "";
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::size_t count;
    while (std::cin >> count) {
        std::array<Outline, 2> input;
        for (auto& face : input) {
            if (&face == &input.back()) {
                std::cin >> count;
            }
            Require(count > 0 && count < 1024);
            face.resize(count);
            for (auto& ring : face) {
                std::cin >> count;
                Require(count > 2 && count < 100000);
                ring.resize(count);
                for (auto& point : ring) {
                    std::cin >> point[0] >> point[1] >> point[2];
                }
            }
        }
        Ring picks;
        if (!mode.empty()) {
            std::cin >> count;
            Require(count <= 10000);
            picks.resize(count);
            for (auto& point : picks) {
                std::cin >> point[0] >> point[1] >> point[2];
            }
        }
        Require(bool(std::cin));
        Run(input.front(), input.back(), mode, picks);
    }
    return std::cin.eof() ? 0 : 1;
}
