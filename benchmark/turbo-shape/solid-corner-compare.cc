/**
 * @file solid-corner-compare.cc
 * @brief Replays affine boxes, original corner plans and tetrahedral Boolean differences.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <SmBSplineCurve.h>
#include <SmBrep.h>
#include <SmEdge.h>
#include <SmEdgeuse.h>
#include <SmFace.h>
#include <SmFaceuse.h>
#include <SmLoopuse.h>
#include <SmMerge.h>
#include <SmRegion.h>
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
#include <cstdint>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {
using Point                   = std::array<double, 3>;
using Points                  = std::array<Point, 8>;
using Ring                    = std::vector<Point>;
using Faces                   = std::vector<Ring>;
using Clock                   = std::chrono::steady_clock;
constexpr unsigned kBox[6][4] = {
    {0, 4, 6, 2},
    {1, 3, 7, 5},
    {0, 1, 5, 4},
    {2, 6, 7, 3},
    {0, 2, 3, 1},
    {4, 5, 7, 6}
};

/**
 * @brief Stops a replay when its input or baseline is unusable.
 * @param ok Required condition.
 */
void Require(bool ok) {
    if (!ok) {
        throw std::runtime_error("invalid corner replay");
    }
}

/**
 * @brief Writes binary64 fields without decimal rounding.
 * @param x One measured quantity.
 */
void Emit(double x) {
    std::cout << ' ' << std::bit_cast<std::uint64_t>(x);
}

/**
 * @brief Writes the directed topology and the native volume independently.
 * @param elapsed Operation time excluding creation of the stock.
 * @param volume Measured result volume.
 * @param vertices Number of topological vertices.
 * @param edges Number of undirected edges.
 * @param faces Native faces in traversal order.
 */
void Report(
    Clock::duration elapsed,
    double          volume,
    std::size_t     vertices,
    std::size_t     edges,
    const Faces&    faces) {
    std::cout << std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count();
    Emit(volume);
    std::cout << ' ' << vertices << ' ' << edges << ' ' << faces.size();
    for (const auto& ring : faces) {
        std::cout << ' ' << ring.size();
        for (const auto& p : ring) {
            for (double x : p) {
                Emit(x);
            }
        }
    }
    std::cout << '\n';
}

/**
 * @brief Reads one world coordinate or three distances.
 * @return Input tuple in XYZ order.
 */
Point Read() {
    Point p{};
    std::cin >> p[0] >> p[1] >> p[2];
    Require(bool(std::cin));
    return p;
}

#ifdef TS_REFERENCE_SMLIB
/**
 * @brief Builds an oriented shell using the original planar face and sewing calls.
 * @param context Reference object context.
 * @param points Stock or tetrahedral tool vertices.
 * @param loops Outward polygon rings.
 * @return Owned checked solid.
 */
template <std::size_t N, std::size_t M, std::size_t K>
std::unique_ptr<SmBrep>
Shell(SmContext& context, const std::array<Point, N>& points, const unsigned (&loops)[M][K]) {
    std::unique_ptr<SmBrep> body(new (context) SmBrep());
    for (const auto& loop : loops) {
        SmTArray<SmCurve*> edges;
        for (unsigned j = 0; j < K; ++j) {
            const auto&     a     = points[loop[j]];
            const auto&     b     = points[loop[(j + 1) % K]];
            SmBSplineCurve* curve = nullptr;
            Require(
                SmBSplineCurve::CreateLineSegment(
                    context, 3, SmPoint3d(a[0], a[1], a[2]), SmPoint3d(b[0], b[1], b[2]), curve) ==
                SM_SUCCESS);
            edges.Add(curve);
        }
        SmFace* face = nullptr;
        Require(
            body->CreatePlanarFaceWith3DCurves(body->GetInfiniteRegion(), edges, .01, face) ==
                SM_SUCCESS &&
            face);
    }
    Require(body->StitchAndOrient() == SM_SUCCESS && body->IsManifoldSolid());
    return body;
}

/**
 * @brief Cuts tools computed from the separate Rust planner using the native SMLib Boolean.
 * @param stock Original affine box.
 * @param count Number of planned tools to read.
 */
void Reference(const Points& stock, unsigned count) {
    SmContext       context;
    auto            body = Shell(context, stock, kBox);
    Clock::duration elapsed{};
    bool            ok = true;
    for (unsigned i = 0; i < count; ++i) {
        std::array<Point, 4> toolPoints;
        for (auto& p : toolPoints) {
            p = Read();
        }
        if (!ok) {
            continue;
        }
        constexpr unsigned kTriangles[4][3] = {
            {0, 1, 2},
            {0, 3, 1},
            {1, 3, 2},
            {2, 3, 0}
        };
        auto           tool = Shell(context, toolPoints, kTriangles);
        SmMergeOptions options(false, false, true, false, true);
        SmBrep*        output = nullptr;
        const auto     start  = Clock::now();
        SmMerge        merge(context, body.get(), tool.get(), body->GetTolerance(), 0., &options);
        const auto     status = merge.ManifoldBoolean(SM_BO_DIFFERENCE, output);
        elapsed += Clock::now() - start;
        ok = status == SM_SUCCESS && output == body.get() && output->IsManifoldSolid();
    }
    if (!ok) {
        std::cout << "0\n";
        return;
    }
    SmTArray<SmVector3d> moments;
    double               area = 0., volume = 0., mass = 0.;
    Require(
        body->ComputePreciseProperties(
            1.e-9, SmPoint3d(0., 0., 0.), SmMassPropertyBehavior(), area, volume, mass, moments) ==
        SM_SUCCESS);
    SmTArray<SmFace*>   faces;
    SmTArray<SmVertex*> vertices;
    SmTArray<SmEdge*>   edges;
    body->GetFaces(faces);
    body->GetVertices(vertices);
    body->GetEdges(edges);
    Faces result;
    for (auto* face : faces) {
        SmTArray<SmLoopuse*> loops;
        /*
         * The difference reverses the tool faces in the result. Read the
         * actual void-facing use instead of assuming a surface parameter sense.
         */
        auto* use = face->GetUpwardFaceuse();
        Require(use->GetRegion()->IsVoid() != use->GetMate()->GetRegion()->IsVoid());
        if (!use->GetRegion()->IsVoid()) {
            use = use->GetMate();
        }
        use->GetLoopuses(loops);
        Require(loops.GetSize() == 1);
        SmTArray<SmEdgeuse*> uses;
        loops[0]->GetEdgeuses(uses);
        auto& ring = result.emplace_back();
        for (auto* use : uses) {
            const auto p = use->GetVertexuse()->GetVertex()->GetPoint();
            ring.push_back({p.x, p.y, p.z});
        }
    }
    Report(elapsed, volume, vertices.GetSize(), edges.GetSize(), result);
}
#else
using namespace XOS::TS::Solid;

/**
 * @brief Preserves all binary64 components.
 * @param p World coordinate.
 * @return Native point.
 */
glm::dvec3 Vector(Point p) {
    return {p[0], p[1], p[2]};
}

/**
 * @brief Emits every field of each plan with input endpoint labels for the edges.
 * @param body Immutable input numbering.
 * @param picks World-space vertex picks.
 * @param distances Three world-axis setbacks.
 */
void Plans(const Body& body, std::span<const glm::dvec3> picks, glm::dvec3 distances) {
    const auto cuts = PlanVertexChamfers(body, picks, distances);
    if (!cuts) {
        std::cout << "0\n";
        return;
    }
    std::cout << cuts->size();
    for (const auto& cut : *cuts) {
        std::cout << ' ' << cut.vertex_;
        for (int j = 0; j < 3; ++j) {
            const auto p = body.EdgeVertices(cut.edges_[j]).value();
            std::cout << ' ' << std::min(p.x, p.y) * 8 + std::max(p.x, p.y);
        }
        for (const auto& p : cut.points_) {
            for (int i = 0; i < 3; ++i) {
                Emit(p[i]);
            }
        }
        for (int i = 0; i < 4; ++i) {
            Emit(cut.plane_[i]);
        }
        for (const auto& plane : cut.tool_) {
            for (int i = 0; i < 4; ++i) {
                Emit(plane[i]);
            }
        }
        Emit(cut.volume_);
        Emit(cut.area_);
    }
    std::cout << '\n';
}

/**
 * @brief Plans or publishes the local cut on the same stock.
 * @param points Vertices with stable input labels.
 * @param plan Whether to emit plans alone.
 */
void Local(const Points& points, bool plan) {
    std::vector<glm::dvec3> world;
    for (const auto& p : points) {
        world.push_back(Vector(p));
    }
    std::vector<PlanarFace> sides;
    for (const auto& ring : kBox) {
        sides.emplace_back().outer_.assign(std::begin(ring), std::end(ring));
    }
    const auto held  = HeldKernel::Hold(Body::FromFaces(world, sides)).value();
    const auto sizes = Vector(Read());
    unsigned   count;
    std::cin >> count;
    Require(count > 0 && count <= 32);
    std::vector<glm::dvec3> picks;
    for (unsigned i = 0; i < count; ++i) {
        unsigned label;
        std::cin >> label;
        Require(label < 8);
        picks.push_back(Vector(Read()));
    }
    if (plan) {
        Plans(held.Native(), picks, sizes);
        return;
    }
    VertexChamferHistory history;
    const auto           start   = Clock::now();
    const auto           result  = HeldKernel::ChamferVertices(held, picks, sizes, &history);
    const auto           elapsed = Clock::now() - start;
    if (!result) {
        std::cout << "0\n";
        return;
    }
    const auto& body  = result->Native();
    const auto& shell = body.Shell();
    Require(
        body.Check() && shell.IsClosedManifold() && history.faces_.size() == shell.faces_.size() &&
        history.edges_.size() == shell.edges_.size() && history.corners_.size() == picks.size());
    Faces faces;
    for (std::size_t f = 0; f < shell.faces_.size(); ++f) {
        Require(body.FaceLoops(f).size() == 1);
        auto& ring = faces.emplace_back();
        for (const auto& use : body.FaceEdges(f)) {
            const auto p = shell.vertices_[use.vertex_];
            ring.push_back({p.x, p.y, p.z});
        }
    }
    Report(elapsed, body.Volume(), shell.vertices_.size(), shell.edges_.size(), faces);
}
#endif
}

/**
 * @brief Reads one affine stock followed by dimensions and picks or reference tools.
 * @param argc Argument count.
 * @param argv Optional --plan for the local planner.
 * @return Zero after a complete stream.
 */
int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    while (std::cin >> std::ws && !std::cin.eof()) {
        Points points;
        for (auto& p : points) {
            p = Read();
        }
#ifdef TS_REFERENCE_SMLIB
        Require(argc == 1 && argv[0]);
        unsigned count = 0;
        std::cin >> count;
        Require(count > 0 && count <= 8);
        Reference(points, count);
#else
        Local(points, argc == 2 && std::string_view(argv[1]) == "--plan");
#endif
    }
    return std::cin.eof() ? 0 : 1;
}
