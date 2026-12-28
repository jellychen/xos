/**
 * @file solid-swept-sheet-compare.cc
 * @brief Compares uncapped linear, path rotational sweeps and lofts on identical binary64 input and
 * oriented use order.
 */

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <SmAxis2Placement.h>
#include <SmBSplineCurve.h>
#include <SmBSplineSurface.h>
#include <SmBrep.h>
#include <SmEdge.h>
#include <SmEdgeuse.h>
#include <SmFace.h>
#include <SmFaceuse.h>
#include <SmLoopuse.h>
#include <SmPrimitiveCreation.h>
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
#include <cstdint>
#include <iostream>
#include <map>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {
using Row   = std::vector<std::array<double, 3>>;
using Route = std::vector<std::array<double, 4>>;
using Clock = std::chrono::steady_clock;

/**
 * @brief Parallel planes and the number of consecutive profile pieces at each level.
 */
struct Levels {
    unsigned              degree_ = 0;
    std::vector<unsigned> sizes_;
    std::vector<double>   offsets_;
};

/**
 * @brief Decodes a fixture scalar without a decimal round trip.
 * @return Original binary64 value.
 * @throws std::runtime_error On truncated input.
 */
double Read() {
    std::uint64_t bits = 0;
    if (!(std::cin >> bits)) {
        throw std::runtime_error("incomplete fixture");
    }
    return std::bit_cast<double>(bits);
}

/**
 * @brief Appends a point or homogeneous control to the transcript.
 * @param x First component.
 * @param y Second component.
 * @param z Third component.
 * @param weight Homogeneous weight, one for a vertex.
 */
void Emit(double x, double y, double z, double weight = 1.) {
    for (double v : {x, y, z, weight}) {
        std::cout << ' ' << std::bit_cast<std::uint64_t>(v);
    }
}

/**
 * @brief Executes one sweep and reports incidence, control poles and directed vertices.
 * @param rows Control points and weights. One entry encodes the center and radius of a circle.
 * @param axis Signed coordinate frame.
 * @param low Initial level.
 * @param high Terminal level or signed angular span in radians.
 * @param rotate Rotate about the positive sketch X axis instead of extruding.
 * @param path Optional rational path from world coordinates and a positive weight.
 * @param follow Turn with the path tangent.
 * @param levels Optional loft degree, chain sizes and offsets by piece.
 * @param pieces Wrap the native path span in the point-piece entry point.
 * @throws std::runtime_error If a reference surface or generator cannot be read.
 */
void Run(
    const std::vector<Row>& rows,
    unsigned                axis,
    double                  low,
    double                  high,
    bool                    rotate,
    const Route&            path,
    bool                    follow,
    [[maybe_unused]] bool   pieces,
    const Levels&           levels) {
    const bool        loft = !levels.sizes_.empty();
    const auto        i = axis % 3, j = (axis + 1) % 3;
    const double      sign = axis < 3 ? 1. : -1.;
    Clock::time_point begin, end;
#ifdef TS_REFERENCE_SMLIB
    const auto                                   k = (axis + 2) % 3;
    SmContext                                    context;
    std::unique_ptr<SmBrep>                      body(new (context) SmBrep());
    SmPrimitiveCreation                          build(body->GetInfiniteRegion());
    SmTArray<SmCurve*>                           curves;
    std::vector<std::unique_ptr<SmBSplineCurve>> owned;
    unsigned                                     index = 0;
    for (const auto& row : rows) {
        const auto          height = loft ? levels.offsets_[index++] : low;
        SmTArray<SmPoint3d> points;
        SmTArray<double>    weights, knots;
        SmTArray<ULONG>     mult;
        for (const auto& p : row) {
            double xyz[3]{};
            xyz[i] = p[0];
            xyz[j] = sign * p[1];
            xyz[k] = 0. + sign * height;
            points.Add(SmPoint3d(xyz[0], xyz[1], xyz[2]));
            weights.Add(p[2]);
        }
        SmBSplineCurve* curve = nullptr;
        if (row.size() == 1) {
            double u[3]{}, v[3]{};
            u[i] = 1.;
            v[j] = sign;
            const SmAxis2Placement frame(
                points[0], SmVector3d(u[0], u[1], u[2]), SmVector3d(v[0], v[1], v[2]));
            SmBSplineCurve::CreateCircleSegment(
                context, 3, frame, row[0][2], 0., 360., SM_CO_QUADRATIC, curve);
        } else if (row.size() == 2) {
            SmBSplineCurve::CreateLineSegment(context, 3, points[0], points[1], curve);
        } else {
            knots.Add(0.);
            knots.Add(1.);
            mult.Add(ULONG(row.size()));
            mult.Add(ULONG(row.size()));
            SmBSplineCurve::CreateCanonical(
                context,
                3,
                ULONG(row.size() - 1),
                points,
                SM_CF_UNSPECIFIED,
                mult,
                knots,
                SM_KT_UNSPECIFIED,
                &weights,
                nullptr,
                curve);
        }
        if (!curve) {
            throw std::runtime_error("invalid generator");
        }
        if (loft || !path.empty()) {
            owned.emplace_back(curve);
        }
        curves.Add(curve);
    }
    double normal[3]{};
    normal[k] = sign;
    double along[3]{};
    along[i]           = high < 0. ? -1. : 1.;
    const auto degrees = std::abs(high) * 180. / std::numbers::pi;
    SmStatus   status;
    if (loft) {
        SmTArray<ULONG> sizes;
        for (auto n : levels.sizes_) {
            sizes.Add(n);
        }
        SmTArray<SmBoolean> taken;
        SmTArray<SmFace*>   start, walls, finish;
        begin  = Clock::now();
        status = build.CreateSkinPrimitive(
            sizes, curves, 0., levels.degree_, FALSE, start, walls, finish, taken);
        end = Clock::now();
        for (ULONG a = 0; a < taken.GetSize(); ++a) {
            if (taken[a]) {
                owned.at(a).release();
            }
        }
    } else if (!path.empty()) {
        SmTArray<SmPoint3d> points;
        SmTArray<double>    weights, knots;
        SmTArray<ULONG>     mult;
        for (const auto& p : path) {
            points.Add(SmPoint3d(p[0], p[1], p[2]));
            weights.Add(p[3]);
        }
        knots.Add(0.);
        knots.Add(1.);
        mult.Add(ULONG(path.size()));
        mult.Add(ULONG(path.size()));
        SmBSplineCurve* rail = nullptr;
        if (SmBSplineCurve::CreateCanonical(
                context,
                3,
                ULONG(path.size() - 1),
                points,
                SM_CF_UNSPECIFIED,
                mult,
                knots,
                SM_KT_UNSPECIFIED,
                &weights,
                nullptr,
                rail) != SM_SUCCESS ||
            !rail) {
            throw std::runtime_error("invalid path");
        }
        std::unique_ptr<SmBSplineCurve> holder(rail);
        SmSweepOptions                  options;
        options.bTranslationalSweep = !follow;
        options.bMoveToProfile      = TRUE;
        SmTArray<SmFace*> start, walls, finish;
        begin  = Clock::now();
        status = build.CreateCurveSweep(
            curves, rail, nullptr, nullptr, 1.e-5, &options, start, walls, finish, FALSE);
        end = Clock::now();
    } else {
        begin  = Clock::now();
        status = rotate ? build.CreateRotationalSweep(
                              curves,
                              SmPoint3d(0., 0., 0.),
                              SmVector3d(along[0], along[1], along[2]),
                              degrees,
                              1,
                              FALSE,
                              FALSE)
                        : build.CreateLinearSweep(
                              curves,
                              SmVector3d(normal[0], normal[1], normal[2]),
                              high - low,
                              1,
                              FALSE,
                              FALSE);
        end    = Clock::now();
    }
    const bool ok = status == SM_SUCCESS;
    std::cout << ok;
    if (ok) {
        SmTArray<SmFace*>   faces;
        SmTArray<SmEdge*>   edges;
        SmTArray<SmVertex*> vertices;
        body->GetFaces(faces);
        body->GetEdges(edges);
        body->GetVertices(vertices);
        std::cout << ' ' << int(body->IsSheet()) << ' ' << faces.GetSize() << ' ' << edges.GetSize()
                  << ' ' << vertices.GetSize();
        std::map<const SmEdge*, unsigned> seen;
        for (auto* face : faces) {
            const auto* surface = dynamic_cast<const SmBSplineSurface*>(face->GetSurface());
            if (!surface) {
                throw std::runtime_error("missing support");
            }
            const auto u = surface->GetNumberControlPoints(SM_SP_U);
            const auto v = surface->GetNumberControlPoints(SM_SP_V);
            std::cout << ' ' << u << ' ' << v;
            if (loft || !path.empty()) {
                for (auto dir : {SM_SP_U, SM_SP_V}) {
                    SmTArray<double> knots;
                    SmTArray<ULONG>  repeats;
                    if (surface->GetKnots(dir, knots, &repeats) != SM_SUCCESS) {
                        throw std::runtime_error("missing path knots");
                    }
                    std::cout << ' ' << surface->GetDegree(dir);
                    for (ULONG n = 0; n < knots.GetSize(); ++n) {
                        for (ULONG k = 0; k < repeats[n]; ++k) {
                            std::cout << ' ' << std::bit_cast<std::uint64_t>(knots[n]);
                        }
                    }
                }
            }
            for (ULONG y = 0; y < v; ++y) {
                for (ULONG x = 0; x < u; ++x) {
                    SmPoint3d point;
                    double    w = 1.;
                    if (surface->GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL, x, y, point, w) !=
                        SM_SUCCESS) {
                        throw std::runtime_error("missing pole");
                    }
                    Emit(point.x, point.y, point.z, w);
                }
            }
            SmTArray<SmLoopuse*> loops;
            face->GetUpwardFaceuse()->GetLoopuses(loops);
            std::cout << ' ' << loops.GetSize();
            for (auto* loop : loops) {
                SmTArray<SmEdgeuse*> uses;
                loop->GetEdgeuses(uses);
                std::cout << ' ' << uses.GetSize();
                for (auto* use : uses) {
                    const auto p    = use->GetVertexuse()->GetVertex()->GetPoint();
                    const auto edge = seen.try_emplace(use->GetEdge(), unsigned(seen.size())).first;
                    std::cout << ' ' << edge->second;
                    Emit(p.x, p.y, p.z);
                }
            }
        }
    }
#else
    using namespace XOS::TS::Solid;
    PlaneForm plane;
    plane.du_ = plane.dv_ = glm::dvec3(0.);
    plane.du_[i]          = 1.;
    plane.dv_[j]          = sign;
    std::array<SketchChain, 1> chains;
    for (const auto& row : rows) {
        const auto point = [&](unsigned n) { return glm::dvec2(row[n][0], row[n][1]); };
        if (row.size() == 1) {
            chains.front().emplace_back(
                CircularArc{point(0), row[0][2], 0., 2. * std::numbers::pi});
        } else if (row.size() == 2) {
            chains.front().emplace_back(PlanarLine{point(0), point(1)});
        } else if (row.size() == 3) {
            chains.front().emplace_back(ConicSegment{point(0), point(1), point(2), row[1][2]});
        } else {
            chains.front().emplace_back(PlanarCubic{point(0), point(1), point(2), point(3)});
        }
    }
    const auto report = [&](const auto& sheet) {
        end = Clock::now();
        std::cout << bool(sheet);
        if (sheet) {
            const auto& top = sheet->Incidence();
            std::cout << ' ' << top.IsSheet() << ' ' << sheet->Faces().size() << ' '
                      << top.Edges().Ids().size() << ' ' << top.Vertices().Ids().size();
            std::map<unsigned, unsigned> seen;
            for (std::size_t f = 0; f < sheet->Faces().size(); ++f) {
                const auto surface = [&] {
                    if constexpr (requires { sheet->Support(f); }) {
                        return sheet->Support(f);
                    } else {
                        return sheet->Faces()[f];
                    }
                }();
                const auto& net = *surface.ControlNet();
                std::cout << ' ' << net.basis_[0].Count() << ' ' << net.basis_[1].Count();
                if (loft || !path.empty()) {
                    for (const auto& basis : net.basis_) {
                        std::cout << ' ' << basis.Degree();
                        for (double knot : basis.Knots()) {
                            std::cout << ' ' << std::bit_cast<std::uint64_t>(knot);
                        }
                    }
                }
                for (const auto p : net.controls_) {
                    Emit(p.x, p.y, p.z, p.w);
                }
                const auto loops = *top.FaceLoops(f);
                std::cout << ' ' << loops.size();
                for (const auto& loop : loops) {
                    const auto& uses = std::get<0>(loop);
                    std::cout << ' ' << uses.size();
                    for (const auto& [edge, forward] : uses) {
                        const auto pair = *top.EdgeVertices(edge);
                        const auto p    = *sheet->VertexPoint(pair[!forward]);
                        const auto index =
                            (loft || rotate || !path.empty())
                                ? seen.try_emplace(edge, unsigned(seen.size())).first->second
                                : edge;
                        std::cout << ' ' << index;
                        Emit(p.x, p.y, p.z);
                    }
                }
            }
        }
    };
    if (loft) {
        std::vector<LoftProfile> profiles;
        unsigned                 first = 0;
        for (auto n : levels.sizes_) {
            auto placed                    = plane;
            placed.origin_[(axis + 2) % 3] = sign * levels.offsets_[first];
            profiles.push_back({placed, std::span(chains.front()).subspan(first, n)});
            first += n;
        }
        begin = Clock::now();
        report(HeldKernel::LoftSheet(profiles, levels.degree_));
    } else if (!path.empty()) {
        std::vector<glm::dvec4> controls;
        for (const auto& p : path) {
            controls.emplace_back(p[0] * p[3], p[1] * p[3], p[2] * p[3], p[3]);
        }
        const auto rail =
            Curve::Adopt(*Basis::Uniform(unsigned(path.size() - 1)), std::move(controls)).value();
        const auto       frame  = follow ? SweepFrame::FOLLOW : SweepFrame::TRANSLATE;
        const auto       curves = std::span(&rail, 1);
        const std::array piece{
            PointPiece{{}, curves}
        };
        begin = Clock::now();
        if (pieces) {
            report(HeldKernel::SweepSheet(plane, chains, piece, frame));
        } else {
            report(HeldKernel::SweepSheet(plane, chains, curves, frame));
        }
    } else if (rotate) {
        begin = Clock::now();
        report(HeldKernel::RevolveSheet(plane, chains, {0., 0.}, {1., 0.}, 0., high));
    } else {
        begin = Clock::now();
        report(HeldKernel::ExtrudeSheet(plane, chains, low, high));
    }
#endif
    std::cout << ' ' << std::chrono::duration_cast<std::chrono::nanoseconds>(end - begin).count()
              << '\n';
}
}

/**
 * @brief Reads a stream of sketch chains.
 * @param argc Number of arguments.
 * @param argv Optional --loft, --revolve, --path (translation) or --follow, optionally followed by
 * --pieces.
 * @return Zero after all records have been processed.
 * @throws std::runtime_error On a malformed fixture or incomplete reference record.
 */
int main(int argc, char** argv) {
    const bool loft   = argc == 2 && std::string_view(argv[1]) == "--loft";
    const bool rotate = argc == 2 && std::string_view(argv[1]) == "--revolve";
    const bool pieces = argc == 3 && std::string_view(argv[2]) == "--pieces";
    const bool follow = (argc == 2 || pieces) && std::string_view(argv[1]) == "--follow";
    const bool along  = follow || ((argc == 2 || pieces) && std::string_view(argv[1]) == "--path");
    if (argc != 1 && !along && !rotate && !loft) {
        return 1;
    }
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    unsigned count = 0, axis = 0;
    while (std::cin >> count >> axis) {
        Levels levels;
        if (loft) {
            if (count < 2 || count > 50 || !(std::cin >> levels.degree_) || !levels.degree_ ||
                levels.degree_ > 3) {
                return 1;
            }
            levels.sizes_.resize(count);
            for (auto& n : levels.sizes_) {
                if (!(std::cin >> n) || !n || n > 1024) {
                    return 1;
                }
                levels.offsets_.insert(levels.offsets_.end(), n, Read());
            }
            count = unsigned(levels.offsets_.size());
        }
        const auto       low = loft ? 0. : Read(), high = loft ? 0. : Read();
        std::vector<Row> rows(count);
        for (auto& row : rows) {
            unsigned n = 0;
            if (!(std::cin >> n) || n < 1 || n > 4) {
                throw std::runtime_error("bad degree");
            }
            row.resize(n);
            for (auto& p : row) {
                for (double& value : p) {
                    value = Read();
                }
            }
        }
        if (rotate && low != 0.) {
            return 1;
        }
        Route path;
        if (along) {
            unsigned size;
            if (!(std::cin >> size) || size < 2 || size > 17) {
                return 1;
            }
            path.resize(size);
            for (auto& pole : path) {
                for (auto& value : pole) {
                    value = Read();
                }
            }
        }
        Run(rows, axis, low, high, rotate, path, follow, pieces, levels);
    }
    return std::cin.eof() ? 0 : 1;
}
