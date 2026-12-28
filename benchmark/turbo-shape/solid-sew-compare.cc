/**
 * @file solid-sew-compare.cc
 * @brief Compares independent face assemblies with SMLib including every directed corner.
 */

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <SmAxis2Placement.h>
#include <SmBrep.h>
#include <SmCurve.h>
#include <SmSurface.h>
#include <SmEdge.h>
#include <SmEdgeuse.h>
#include <SmFace.h>
#include <SmFaceuse.h>
#include <SmPrimitiveCreation.h>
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
using Point = std::array<double, 3>;
using Loop  = std::vector<Point>;
using Clock = std::chrono::steady_clock;

/**
 * @brief Stops a replay on a failed precondition.
 * @param ok Expected condition.
 */
void Check(bool ok) {
    if (!ok) {
        throw std::runtime_error("invalid stitch fixture");
    }
}

#ifdef TS_REFERENCE_SMLIB
/**
 * @brief Walks the original oriented boundary.
 * @param face Native planar face.
 * @return Corners in upward order.
 */
Loop Ring(SmFace& face) {
    SmTArray<SmEdgeuse*> uses;
    face.GetUpwardFaceuse()->GetEdgeuses(uses);
    Loop loop;
    for (auto* use : uses) {
        const auto p = use->GetVertexuse()->GetVertex()->GetPoint();
        loop.push_back({p.x, p.y, p.z});
    }
    return loop;
}
#else
using namespace XOS::TS::Solid;

/**
 * @brief Walks the solid's directed boundary.
 * @param body Solid snapshot.
 * @param face Face slot.
 * @return Corners in outward order.
 */
Loop Ring(const Body& body, std::size_t face) {
    Loop loop;
    for (const auto& use : body.FaceEdges(face)) {
        const auto p = body.Shell().vertices_[use.vertex_];
        loop.push_back({p.x, p.y, p.z});
    }
    return loop;
}
#endif

/**
 * @brief Selects one side in world space.
 * @param loop Four original corners.
 * @param side Axis and side.
 * @param origin Lower corner.
 * @param size Box dimensions.
 * @return Whether all corners lie on this side.
 */
bool Match(const Loop& loop, unsigned side, const Point& origin, const Point& size) {
    const unsigned axis       = side / 2;
    const double   coordinate = origin[axis] + ((side % 2) ? size[axis] : 0.);
    return std::ranges::all_of(loop, [&](const Point& p) { return p[axis] == coordinate; });
}

/**
 * @brief Converts the two point types without numeric conversions.
 * @param point Kernel position.
 * @return Cartesian components.
 */
template <class P>
Point Coordinates(const P& point) {
    return {point.x, point.y, point.z};
}

/**
 * @brief Geometry samples keyed independently of the original enumeration.
 */
struct Samples {
    /**
     * @brief Welded vertex positions and individual radii.
     */
    std::vector<std::array<double, 4>> vertices_;

    /**
     * @brief Topological endpoints, curve endpoints, midpoint and edge zone.
     */
    std::vector<std::array<double, 16>> edges_;

    /**
     * @brief Center of each rectangular support domain.
     */
    std::vector<Point> faces_;

    /**
     * @brief Stores one line in the direction of increasing endpoint order.
     * @param a First topological point.
     * @param b Last topological point.
     * @param p First spatial point.
     * @param q Last spatial point.
     * @param mid Midpoint of the curve.
     * @param zone Edge tolerance.
     */
    void Add(Point a, Point b, Point p, Point q, Point mid, double zone) {
        if (b < a) {
            std::swap(a, b);
            std::swap(p, q);
        }
        edges_.push_back(
            {a[0],
             a[1],
             a[2],
             b[0],
             b[1],
             b[2],
             p[0],
             p[1],
             p[2],
             q[0],
             q[1],
             q[2],
             mid[0],
             mid[1],
             mid[2],
             zone});
    }

    /**
     * @brief Writes one independent table in canonical order.
     * @param table Rows of double values.
     */
    template <class Rows>
    static void Write(Rows& table) {
        std::ranges::sort(table);
        std::cout << ' ' << table.size();
        for (const auto& row : table) {
            for (const auto value : row) {
                std::cout << ' ' << std::bit_cast<std::uint64_t>(value);
            }
        }
    }

    /**
     * @brief Outputs the geometry of closed results without normalizing tolerances.
     * @param ok Operation success.
     * @param closed Manifold closure.
     */
    void Print(bool ok, bool closed) {
        std::cout << ok << ' ' << closed;
        Write(vertices_);
        Write(edges_);
        Write(faces_);
        std::cout << '\n';
    }
};

/**
 * @brief Stitches faces copied separately, optionally subdividing or offsetting the lid.
 * @param size Outer box dimensions.
 * @param strips Number of coplanar lid faces, zero leaves the box open.
 * @param gap Vertical offset of the lid.
 * @param tol First stitch distance.
 * @param reverse Bit mask of faces to flip before sewing.
 * @param geometry Compare spatial curves, supports and vertex zones.
 * @param merge Bit mask of interior roof divisions to dissolve after sewing.
 */
void Replay(
    const Point& size,
    unsigned     strips,
    double       gap,
    double       tol,
    unsigned     reverse,
    bool         geometry,
    unsigned     merge) {
    Samples samples;
#ifdef TS_REFERENCE_SMLIB
    SmContext               context;
    std::unique_ptr<SmBrep> result(new (context) SmBrep());
#else
    std::vector<HeldSheet> parts;
#endif
    for (unsigned i = 0; i < 5 + strips; ++i) {
        const auto side = std::min(i, 5u);
        Point      origin{}, span = size;
        if (i >= 5) {
            span[0] /= strips;
            origin[0] = span[0] * (i - 5);
            origin[2] = gap;
        }
        const bool flip = (reverse >> (i % 32)) & 1;
#ifdef TS_REFERENCE_SMLIB
        std::unique_ptr<SmBrep> source(new (context) SmBrep());
        SmPrimitiveCreation     create(source->GetInfiniteRegion());
        Check(
            create.CreateBox(
                span[0],
                span[1],
                span[2],
                SmAxis2Placement(origin[0], origin[1], origin[2], 1., 0., 0., 0., 1., 0.)) ==
            SM_SUCCESS);
        SmTArray<SmFace*> faces, selected;
        source->GetFaces(faces);
        for (auto* face : faces) {
            if (Match(Ring(*face), side, origin, span)) {
                selected.Add(face);
            }
        }
        Check(selected.GetSize() == 1);
        Check(source->CopyFaces(selected, result.get()) == SM_SUCCESS);
        if (flip) {
            result->GetFaces(faces);
            for (auto* face : faces) {
                auto loop = Ring(*face);
                if (Match(loop, side, origin, span) &&
                    std::ranges::all_of(loop, [&](const Point& p) {
                        return p[0] >= origin[0] && p[0] <= origin[0] + span[0];
                    })) {
                    Check(face->FlipFaceOrientation() == SM_SUCCESS);
                }
            }
        }
#else
        const auto source =
            HeldKernel::Hold(Box({span[0], span[1], span[2]}, {origin[0], origin[1], origin[2]}));
        Check(bool(source));
        const auto& body = source->Native();
        for (std::size_t f = 0; f < body.Counts().faces_; ++f) {
            if (!Match(Ring(body, f), side, origin, span)) {
                continue;
            }
            auto sheet = HeldKernel::CopyFacesByIndex(*source, std::array{f});
            Check(bool(sheet));
            if (flip) {
                sheet = HeldKernel::ReverseFacesByIndex(*sheet, {});
            }
            Check(bool(sheet));
            parts.push_back(std::move(*sheet));
        }
        Check(parts.size() == i + 1);
#endif
    }
    std::vector<Loop> loops;
    std::size_t       vertices = 0, edges = 0, free = 0;
    bool              closed   = false;
    const auto        dissolve = [&](const Point& a, const Point& b) {
        if (a[1] == b[1] || a[2] < size[2] * .5 || b[2] < size[2] * .5) {
            return false;
        }
        const auto column = std::lround(a[0] * strips / size[0]);
        return column == std::lround(b[0] * strips / size[0]) && column > 0 && column < strips &&
               column <= 32 && (merge & (1u << (column - 1)));
    };
    auto start = Clock::now();
#ifdef TS_REFERENCE_SMLIB
    auto status = result->StitchAndOrient(tol);
    if (merge) {
        Check(status == SM_SUCCESS && result->IsManifoldSolid());
        SmTArray<SmEdge*> all, keep;
        result->GetEdges(all);
        for (auto* edge : all) {
            if (!dissolve(
                    Coordinates(edge->GetStartVertex()->GetPoint()),
                    Coordinates(edge->GetEndVertex()->GetPoint()))) {
                keep.Add(edge);
            }
        }
        Check(keep.GetSize() < all.GetSize());
        start  = Clock::now();
        status = result->RemoveTopologicalEdgesAndVertices(&keep);
    }
    const auto          elapsed = Clock::now() - start;
    SmTArray<SmFace*>   faces;
    SmTArray<SmVertex*> points;
    SmTArray<SmEdge*>   segments;
    result->GetFaces(faces);
    result->GetVertices(points);
    result->GetEdges(segments);
    vertices = points.GetSize();
    edges    = segments.GetSize();
    closed   = result->IsManifoldSolid();
    for (auto* e : segments) {
        free += e->IsLamina();
    }
    for (auto* f : faces) {
        loops.push_back(Ring(*f));
    }
    const bool ok = status == SM_SUCCESS;
    if (geometry && closed) {
        for (auto* vertex : points) {
            const auto p = vertex->GetPoint();
            samples.vertices_.push_back({p.x, p.y, p.z, vertex->GetTolerance()});
        }
        for (auto* edge : segments) {
            const auto interval = edge->GetInterval();
            SmPoint3d  p, q, mid;
            Check(edge->GetCurve()->EvaluatePoint(interval.GetMin(), p) == SM_SUCCESS);
            Check(edge->GetCurve()->EvaluatePoint(interval.GetMax(), q) == SM_SUCCESS);
            Check(edge->GetCurve()->EvaluatePoint(interval.GetMid(), mid) == SM_SUCCESS);
            samples.Add(
                Coordinates(edge->GetStartVertex()->GetPoint()),
                Coordinates(edge->GetEndVertex()->GetPoint()),
                Coordinates(p),
                Coordinates(q),
                Coordinates(mid),
                edge->GetTolerance());
        }
        for (auto* face : faces) {
            auto*      surface = face->GetSurface();
            SmPoint3d  p;
            const auto domain = merge ? face->GetUVDomain() : surface->GetNaturalUVDomain();
            Check(surface->EvaluatePoint(domain.GetMid(), p) == SM_SUCCESS);
            samples.faces_.push_back(Coordinates(p));
        }
    }
#else
    const auto sheet   = HeldKernel::Stitch(parts, tol);
    auto       elapsed = Clock::now() - start;
    auto       result  = sheet ? sheet->ClosedBody() : std::optional<HeldBody>{};
    if (merge) {
        Check(bool(result));
        const auto&              body  = result->Native();
        const auto&              shell = body.Shell();
        std::vector<std::size_t> selected;
        for (std::size_t i = 0; i < shell.edges_.size(); ++i) {
            const auto pair = body.EdgeVertices(i).value();
            if (dissolve(
                    Coordinates(shell.vertices_[pair.x]), Coordinates(shell.vertices_[pair.y]))) {
                selected.push_back(i);
            }
        }
        Check(!selected.empty());
        start       = Clock::now();
        auto joined = result->MergeFaces(selected);
        elapsed     = Clock::now() - start;
        result      = std::move(joined);
    }
    const bool ok = bool(result);
    if (result) {
        const auto& body = result->Native();
        Check(bool(body.Check()) && sheet->Incidence().CheckStructure());
        vertices = body.Shell().vertices_.size();
        edges    = body.Shell().edges_.size();
        closed   = body.Shell().IsClosedManifold();
        if (geometry && closed) {
            const auto& shell = body.Shell();
            for (unsigned i = 0; i < vertices; ++i) {
                const auto p = shell.vertices_[i];
                samples.vertices_.push_back({p.x, p.y, p.z, result->VertexTolerance(i).value()});
            }
            for (unsigned i = 0; i < edges; ++i) {
                const auto pair  = body.EdgeVertices(i).value();
                const auto curve = body.EdgeCurve(i).value();
                const auto exact = std::get<SpatialLine>(curve.Exact().curve_);
                Check(exact[0] == curve.Point(0.) && exact[1] == curve.Point(1.));
                for (double f : {0., .5, 1.}) {
                    Check(curve.Point(f) == shell.EdgePoint(i, f));
                }
                samples.Add(
                    Coordinates(shell.vertices_[pair.x]),
                    Coordinates(shell.vertices_[pair.y]),
                    Coordinates(curve.Point(0.).value()),
                    Coordinates(curve.Point(1.).value()),
                    Coordinates(curve.Point(.5).value()),
                    body.EdgeTolerance(i).value());
            }
            for (unsigned i = 0; i < shell.faces_.size(); ++i) {
                const auto uses = body.FaceEdges(i);
                auto       low = uses.front().uv_, high = low;
                for (const auto& use : uses) {
                    low  = glm::min(low, use.uv_);
                    high = glm::max(high, use.uv_);
                }
                const auto uv = (low + high) * .5;
                samples.faces_.push_back(
                    Coordinates(body.ExactFace(i)->Parameters().Point(uv.x, uv.y).value()));
            }
        }
        for (const auto& rim : sheet->Rims()) {
            free += rim.size();
        }
        for (std::size_t f = 0; f < body.Counts().faces_; ++f) {
            loops.push_back(Ring(body, f));
        }
    }
#endif
    if (geometry) {
        samples.Print(ok, closed);
        return;
    }
    std::cout << std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count() << ' ' << ok
              << ' ' << closed << ' ' << vertices << ' ' << edges << ' ' << free << ' '
              << loops.size();
    for (auto& loop : loops) {
        std::rotate(loop.begin(), std::min_element(loop.begin(), loop.end()), loop.end());
    }
    std::ranges::sort(loops);
    for (const auto& loop : loops) {
        std::cout << ' ' << loop.size();
        for (const auto& point : loop) {
            for (const auto v : point) {
                std::cout << ' ' << std::bit_cast<std::uint64_t>(v);
            }
        }
    }
    std::cout << '\n';
}
}

/**
 * @brief Reads independent assembly cases until end of stream.
 * @param argc Command line argument count.
 * @param argv Optional geometry output switch.
 * @return Zero for a complete replay.
 */
int main(int argc, char** argv) {
    const bool geometry   = argc > 1 && std::string_view(argv[1]) == "--geometry";
    const bool regularize = argc > 1 && std::string_view(argv[argc - 1]) == "--merge";
    Point      size;
    unsigned   strips, reverse;
    double     gap, tol;
    while (std::cin >> size[0] >> size[1] >> size[2] >> strips >> gap >> tol >> reverse) {
        unsigned merge = 0;
        if (regularize) {
            Check(bool(std::cin >> merge) && merge != 0);
        }
        Replay(size, strips, gap, tol, reverse, geometry, merge);
    }
    return std::cin.eof() ? 0 : 1;
}
