/**
 * @file solid-planar-edit-compare.cc
 * @brief Replays open planar trims using independent SMLib and held sheet construction.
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
#include <SmPlane.h>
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
#include <iostream>
#include <memory>
#include <stdexcept>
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
        throw std::runtime_error("planar trim replay");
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

/**
 * @brief Exercises one disconnected pair of holes on a notched outline.
 * @param op Zero builds, one removes the first hole, two remove both, three restore the span,
 * and four offset the complete sheet.
 * @param axis Placement and normal direction.
 * @param rings Explicit binary64 points in the three shared input rings.
 * @param pick Point in the first hole.
 * @param distance Signed displacement.
 */
void Run(int op, unsigned axis, const std::array<Ring, 3>& rings, Point pick, double distance) {
    std::array<Point, 4> support{};
    std::vector<Ring>    result;
    bool                 ok = false;
    Clock::time_point    start, stop;
#ifdef TS_REFERENCE_SMLIB
    SmContext               context;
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
    start = Clock::now();
    ok    = body->CreatePlanarFacesWith3DCurves(body->GetInfiniteRegion(), edges, .01, faces) ==
         SM_SUCCESS;
    stop = Clock::now();
    if (ok) {
        Require(faces.GetSize() == 1);
        auto*             face = faces[0];
        SmTArray<SmLoop*> original;
        face->GetLoops(original);
        Require(original.GetSize() == 3);
        if (op == 1 || op == 2) {
            SmTArray<SmLoop*> removed;
            for (unsigned i = 1; i < 3; ++i) {
                const auto p = Corners(*original[i]->GetLoopuse()).front();
                if (op == 2 || p[axis % 3] < (rings[0][0][axis % 3] + rings[0][1][axis % 3]) * .5) {
                    removed.Add(original[i]);
                }
            }
            Require(removed.GetSize() == unsigned(op));
            start = Clock::now();
            for (auto* loop : removed) {
                if (face->DeleteInnerLoop(loop) != SM_SUCCESS) {
                    ok = false;
                    break;
                }
            }
            stop = Clock::now();
        } else if (op == 3) {
            std::unique_ptr<SmBrep> fresh(new (context) SmBrep());
            SmSurface*              copy   = nullptr;
            const auto              domain = face->GetUVDomain();
            start                          = Clock::now();
            ok = face->GetSurface()->CopyAndAddAnalytics(context, copy) == SM_SUCCESS &&
                 fresh->CreateFaceFromSurface(copy, domain, face) == SM_SUCCESS;
            stop = Clock::now();
            body = std::move(fresh);
        } else if (op == 4) {
            auto* plane = dynamic_cast<const SmPlane*>(face->GetSurface());
            Require(plane != nullptr);
            SmSurface*       moved = nullptr;
            SmAxis2Placement map;
            map.Translate(plane->GetPosition().GetZAxis() * distance);
            start = Clock::now();
            ok    = plane->CreateOffsetSurface(context, distance, SmApproxTol3d(.01), moved) ==
                     SM_SUCCESS &&
                 body->Transform(map) == SM_SUCCESS;
            stop = Clock::now();
            std::unique_ptr<SmSurface> owner(moved);
            if (ok) {
                const auto* shifted = dynamic_cast<const SmPlane*>(moved);
                Require(shifted != nullptr);
                for (unsigned i = 0; i < 4; ++i) {
                    SmPoint3d p;
                    double    w = 0.;
                    shifted->GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL, i % 2, i / 2, p, w);
                    support[i] = {p.x, p.y, p.z};
                }
            }
        }
        if (ok) {
            Require(face && !body->IsManifoldSolid());
            const auto* plane = dynamic_cast<const SmPlane*>(face->GetSurface());
            Require(plane != nullptr);
            for (unsigned i = 0; i < 4; ++i) {
                SmPoint3d p;
                double    w = 0.;
                plane->GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL, i % 2, i / 2, p, w);
                if (op == 4) {
                    Require(support[i] == Point{p.x, p.y, p.z});
                }
                support[i] = {p.x, p.y, p.z};
            }
            SmTArray<SmLoopuse*> loops;
            face->GetUpwardFaceuse()->GetLoopuses(loops);
            for (auto* loop : loops) {
                result.push_back(Corners(*loop));
            }
        }
    }
#else
    std::vector<PlacedSegment> edges;
    for (const auto& ring : rings) {
        for (std::size_t i = 0; i < ring.size(); ++i) {
            edges.emplace_back(SpatialLine{Vector(ring[i]), Vector(ring[(i + 1) % ring.size()])});
        }
    }
    start     = Clock::now();
    auto base = HeldKernel::PlanarFaces(edges);
    stop      = Clock::now();
    if (base) {
        std::optional<PlanarSheet> edited;
        if (op) {
            const std::array picks{Vector(pick)};
            start = Clock::now();
            if (op == 4) {
                edited = HeldKernel::OffsetSurface(*base, std::array<std::size_t, 1>{0}, distance);
            } else if (op == 1) {
                edited = HeldKernel::Untrim(*base, 0, std::span<const glm::dvec3>(picks));
            } else {
                edited = HeldKernel::Untrim(*base, 0, std::nullopt, op == 3);
            }
            stop = Clock::now();
        }
        const auto& selected = op ? edited : base;
        if (selected) {
            const auto& sheet = *selected;
            const auto& top   = sheet.Incidence();
            Require(top.CheckStructure() && top.IsSheet() && top.Faces().Ids().size() == 1);
            const auto surface = sheet.Support();
            for (unsigned i = 0; i < 4; ++i) {
                const auto p = surface.controls_[i];
                support[i]   = {p.x, p.y, p.z};
            }
            const auto loops = *top.FaceLoops(0);
            for (const auto& loop : loops) {
                auto& ring = result.emplace_back();
                for (const auto& [edge, forward] : std::get<0>(loop)) {
                    const auto vertex = top.EdgeVertices(edge).value()[forward ? 0 : 1];
                    const auto p      = sheet.VertexPoint(vertex).value();
                    ring.push_back({p.x, p.y, p.z});
                }
            }
            ok = true;
        }
    }
#endif
    std::cout << ok;
    if (ok) {
        for (const auto& point : support) {
            Emit(point);
        }
        std::cout << ' ' << result.size();
        for (const auto& ring : result) {
            std::cout << ' ' << ring.size();
            for (const auto& p : ring) {
                Emit(p);
            }
        }
    }
    std::cout << ' ' << std::chrono::duration_cast<std::chrono::nanoseconds>(stop - start).count()
              << '\n';
}
}

/**
 * @brief Executes the supplied edit batch.
 * @return Zero on complete input.
 */
int main() {
    int        op   = 0;
    unsigned   axis = 0;
    const auto read = []() {
        std::uint64_t word = 0;
        Require(bool(std::cin >> word));
        return std::bit_cast<double>(word);
    };
    std::array<Ring, 3> rings{Ring(6), Ring(4), Ring(4)};
    while (std::cin >> op) {
        Require(bool(std::cin >> axis) && op >= 0 && op < 5 && axis < 12);
        const auto  distance = read();
        const Point pick{read(), read(), read()};
        for (auto& ring : rings) {
            for (auto& p : ring) {
                p = {read(), read(), read()};
            }
        }
        Run(op, axis, rings, pick, distance);
    }
    return std::cin.eof() ? 0 : 1;
}
