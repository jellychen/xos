/**
 * @file variable-smlib.cc
 * @brief Executes NVIDIA SMLib directly on shared scalar laws, sections and box inputs.
 */

#include "variable-input.h"
#include "variable-sampling.h"

#include <StdAfx.h>
#include <nurbs.h>
#include <SmAxis2Placement.h>
#include <SmBSplineCurve.h>
#include <SmBSplineSurface.h>
#include <SmBrep.h>
#include <SmEdge.h>
#include <SmEdgeuse.h>
#include <SmFace.h>
#include <SmFilletExecutive.h>
#include <SmPrimitiveCreation.h>
#include <SmVertex.h>
#include <SmLine.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {

using VariableTests::Bits;
using VariableTests::Input;
using VariableTests::Sampling;

/**
 * @brief Transfers a native unit-weight scalar curve to a fillet law.
 * @param context Original allocator.
 * @param row Raw control polygon and knot vector.
 * @return Curve owned by the calling SmBSplineFilletLaw.
 */
SmBSplineCurve* Profile(SmContext& context, Input& row) {
    std::vector<gw_CPOINT> controls(row.radii_.size());
    for (std::size_t i = 0; i < controls.size(); ++i) {
        controls[i].x = row.radii_[i];
        controls[i].w = 1.;
    }
    return new (context) SmBSplineCurve(
        3,
        controls.size() - 1,
        row.knots_.size() - 1,
        row.degree_,
        controls.data(),
        row.knots_.data(),
        &context);
}

/**
 * @brief Evaluates the original law before any surface solver runs.
 * @param context Original allocator.
 * @param row Bounded edge parameter, orientation and law map.
 */
void Jet(SmContext& context, Input& row) {
    SmBSplineFilletLaw law(Profile(context, row), SmExtent1d(row.a_, row.b_));
    double             values[3];
    if (law.Evaluate(row.t_, SmExtent1d(row.lo_, row.hi_), row.reverse_, values) != SM_SUCCESS) {
        throw std::runtime_error("native law failure");
    }
    for (auto v : values) {
        Bits(v);
    }
}

/**
 * @brief Emits all three coordinates of each control at full binary64 precision.
 * @param arc Original polynomial arc.
 */
void Controls(SmBSplineCurve& arc) {
    const auto n = arc.GetNumberControlPoints();
    std::cout << ' ' << n;
    for (unsigned i = 0; i < n; ++i) {
        double    w;
        SmPoint3d p;
        if (arc.GetControlPoint(SM_CP_NON_RATIONAL, i, p, w) != SM_SUCCESS) {
            throw std::runtime_error("native arc control failure");
        }
        Bits(p.x);
        Bits(p.y);
        Bits(p.z);
    }
}

/**
 * @brief Rebuilds the original per-edge placement from two arbitrary radial directions.
 * @param context Native allocator.
 * @param points Center and radial vectors in world coordinates.
 * @param count Optional common size for the second pass.
 * @return Native cubic section.
 */
std::unique_ptr<SmBSplineCurve>
Contact(SmContext& context, const std::array<SmVector3d, 3>& points, ULONG* count) {
    auto [origin, a, b] = points;
    const auto radius   = a.Length();
    if (a.Unitize() != SM_SUCCESS || b.Unitize() != SM_SUCCESS) {
        throw std::runtime_error("native radius");
    }
    auto   axis = a * b;
    double angle;
    if (axis.Unitize() != SM_SUCCESS || axis.CCWAngleBetween(a, b, angle) != SM_SUCCESS) {
        throw std::runtime_error("native angle");
    }
    auto             y = axis * a, x = y * axis;
    SmAxis2Placement placement;
    SmBSplineCurve*  raw = nullptr;
    if (x.Unitize() != SM_SUCCESS || y.Unitize() != SM_SUCCESS ||
        placement.SetCanonical(origin, x, y) != SM_SUCCESS ||
        SmBSplineCurve::ApproximateArc(
            context, 3, count, placement, radius, 0., angle * 180. / SM_PI, .1, raw) !=
            SM_SUCCESS ||
        !raw) {
        throw std::runtime_error("native contact");
    }
    return std::unique_ptr<SmBSplineCurve>(raw);
}

/**
 * @brief Fits independent and shared sections with the native circular generator.
 * @param context Native allocator.
 * @return Zero on a complete stream.
 */
int Contacts(SmContext& context) {
    unsigned id = 0, count = 0;
    while (std::cin >> id) {
        if (!(std::cin >> count) || !count || count > 4096) {
            return 1;
        }
        std::vector<std::array<SmVector3d, 3>>       rows(count);
        std::vector<std::unique_ptr<SmBSplineCurve>> arcs;
        arcs.reserve(count);
        ULONG width = 0;
        for (auto& row : rows) {
            for (auto& p : row) {
                if (!(std::cin >> p.x >> p.y >> p.z)) {
                    return 1;
                }
            }
            arcs.push_back(Contact(context, row, nullptr));
            width = std::max(width, static_cast<ULONG>(arcs.back()->GetNumberOfUniqueKnots() + 2));
        }
        std::cout << id;
        for (unsigned i = 0; i < count; ++i) {
            Controls(*arcs[i]);
            if (arcs[i]->GetNumberControlPoints() != width) {
                arcs[i] = Contact(context, rows[i], &width);
            }
            Controls(*arcs[i]);
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}

/**
 * @brief Fits an arc directly at the shared or per-edge percentage tolerance.
 * @param context Original allocator.
 * @param row Radius and angular sweep.
 */
void Section(SmContext& context, const Input& row) {
    const auto       r = row.radius_;
    SmAxis2Placement frame(r, r, 0., 0., -1., 0., -1., 0., 0.);
    SmBSplineCurve*  raw    = nullptr;
    const auto       status = SmBSplineCurve::ApproximateArc(
        context, 3, nullptr, frame, r, 0., row.degrees_, row.kind_ == 'P' ? .1 : .05, raw);
    std::unique_ptr<SmBSplineCurve> arc(raw);
    if (status != SM_SUCCESS || !arc) {
        throw std::runtime_error("native arc failure");
    }
    Controls(*arc);
}

/**
 * @brief Emits native topology, mass properties and all original vertices.
 * @param stock Native result.
 * @param origin Integration origin in world coordinates.
 */
void Measure(SmBrep& stock, const SmPoint3d& origin = SmPoint3d(0., 0., 0.)) {
    SmTArray<SmVertex*> vertices;
    SmTArray<SmEdge*>   edges;
    SmTArray<SmFace*>   faces;
    stock.GetVertices(vertices);
    stock.GetEdges(edges);
    stock.GetFaces(faces);
    double               area, volume, mass;
    SmTArray<SmVector3d> moments;
    if (!stock.IsManifoldSolid()) {
        std::cout << " invalid-manifold";
        return;
    }
    if (stock.ComputePreciseProperties(
            1.e-9, origin, SmMassPropertyBehavior(), area, volume, mass, moments) != SM_SUCCESS) {
        std::cout << " invalid-properties";
        return;
    }
    if (!(area > 0. && volume > 0.)) {
        std::cout << " invalid-mass " << area << ' ' << volume;
        return;
    }
    std::cout << " ok " << vertices.GetSize() << ' ' << edges.GetSize() << ' ' << faces.GetSize()
              << ' ' << area << ' ' << volume;
    for (unsigned i = 0; i < vertices.GetSize(); ++i) {
        const auto p = vertices[i]->GetPoint();
        std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
    }
}

/**
 * @brief Assigns per-edge laws on the original ordered sequence.
 * @param context Original allocator.
 * @param stock Native box with split edge.
 * @param law Radius profile in chain order.
 * @return Original executive completion status.
 */
SmStatus Chain(SmContext& context, SmBrep& stock, SmBSplineFilletLaw& law) {
    SmTArray<SmEdge*> all, picked;
    stock.GetEdges(all);
    for (double z : {3., 13.}) {
        for (unsigned i = 0; i < all.GetSize(); ++i) {
            double    t, off;
            SmBoolean found = FALSE;
            if (all[i]->ClosestPoint(SmPoint3d(0., 0., z), found, t, off) == SM_SUCCESS && found &&
                off < 1.e-6) {
                picked.Add(all[i]);
            }
        }
    }
    if (picked.GetSize() != 2 || picked[0] == picked[1]) {
        throw std::runtime_error("chain split");
    }

    SmTArray<SmFilletSurfaceGeneratorType> kinds;
    SmTArray<SmFilletSolverType>           solvers;
    SmTArray<double>                       radii;
    for (unsigned i = 0; i < 2; ++i) {
        kinds.Add(SM_FSG_CIRCULAR);
        solvers.Add(SM_FS_VARIABLE_RADIUS);
        radii.Add(1.);
    }
    std::unique_ptr<SmFilletLaw> copy;
    SmFilletExecutive            exec(context);
    SmTArray<SmFilletLaw*>       laws;
    auto                         status = exec.CreateSequenceOfLaws(context, &law, picked, laws);
    if (status != SM_SUCCESS || laws.GetSize() != 2) {
        throw std::runtime_error("native law sequence");
    }
    copy.reset(laws[1]);
    if (std::abs(laws[0]->GetEdgeMap().GetMax() - .3) > 1.e-12 ||
        std::abs(picked[0]->GetStartVertex()->GetPoint().z) > 1.e-10) {
        throw std::runtime_error("native chain orientation");
    }
    status = exec.SetFilletParameters(&stock, picked, kinds, solvers, radii, &laws, 0., 0., 0., 0.);
    return status == SM_SUCCESS ? exec.DoFillet() : status;
}

/**
 * @brief Samples the original fitted support between its intersections with the two physical caps.
 * @param stock Completed native solid.
 * @param row Stock dimensions and oriented source edge.
 * @param sampling Grid resolution or equal-height midline sampling.
 * @param low Physical beginning of the requested edge.
 * @param high Physical end of the requested edge.
 */
void Grid(SmBrep& stock, const Input& row, Sampling sampling, double low, double high) {
    SmTArray<SmFace*> faces;
    stock.GetFaces(faces);
    for (auto* face : faces) {
        auto* surface = face->GetSurface();
        if (!surface->IsKindOf(SmBSplineSurface_TYPE)) {
            continue;
        }
        auto*   band = static_cast<SmBSplineSurface*>(surface);
        ULONG   n, m;
        double* u;
        double* v;
        band->GetKnotsPointers(n, m, u, v);
        if (n <= 4 || m <= 4) {
            continue;
        }
        auto point = [&](double x, double y) {
            SmPoint3d p;
            if (band->EvaluatePoint(SmPoint2d(x, y), p) != SM_SUCCESS) {
                throw std::runtime_error("native sampling");
            }
            return std::array{p.x, p.y, p.z};
        };
        auto cap = [&](double z) {
            double lo = u[0], hi = u[n - 1];
            for (unsigned i = 0; i < 64; ++i) {
                const auto mid = .5 * (lo + hi);
                if (point(mid, v[0])[row.axis_] < z) {
                    lo = mid;
                } else {
                    hi = mid;
                }
            }
            return .5 * (lo + hi);
        };
        const auto first = cap(low), last = cap(high);
        if ((row.kind_ == 'C' || row.kind_ == 'D') &&
            (std::abs(point(first, v[0])[row.axis_] - low) > 1.e-7 ||
             std::abs(point(last, v[0])[row.axis_] - high) > 1.e-7)) {
            continue;
        }
        if (!(last > first)) {
            continue;
        }
        if (sampling == Sampling::MIDLINE) {
            VariableTests::Midline(
                [&](double t) {
                    return point(std::lerp(first, last, t), std::lerp(v[0], v[m - 1], .5));
                },
                low,
                high);
            return;
        }
        std::cout << " grid";
        const unsigned nu = sampling == Sampling::DENSE ? 128 : 16,
                       nv = sampling == Sampling::DENSE ? 16 : 8;
        for (unsigned i = 0; i <= nu; ++i) {
            for (unsigned j = 0; j <= nv; ++j) {
                const auto p = point(
                    std::lerp(first, last, double(i) / nu),
                    std::lerp(v[0], v[m - 1], double(j) / nv));
                std::cout << ' ' << p[0] << ' ' << p[1] << ' ' << p[2];
            }
        }
        return;
    }
}

/**
 * @brief Chooses the same physical starting end independently of the original edge direction.
 * @param context Native allocator.
 * @param row Raw box, pick and law.
 * @param grid Emit the optional interior lattice after the usual body fields.
 * @param origins Remeasure the same completed box at three unit offsets and back at zero.
 * @param sampling Grid resolution or equal-height midline sampling.
 */
void Round(SmContext& context, Input& row, bool grid, bool origins, Sampling sampling) {
    std::unique_ptr<SmBrep> stock(new (context) SmBrep());
    SmPrimitiveCreation     make(stock->GetInfiniteRegion());
    if (row.kind_ == 'C') {
        const std::array<SmPoint3d, 5> points{
            SmPoint3d(0., 0., 0.),
            SmPoint3d(0., 20., 0.),
            SmPoint3d(0., 20., 20.),
            SmPoint3d(0., 0., 20.),
            SmPoint3d(0., 0., 6.)};
        SmTArray<SmCurve*> lines;
        for (unsigned i = 0; i < 5; ++i) {
            lines.Add(new (context) SmLine(points[i], points[(i + 1) % 5], 3, &context));
        }
        if (make.CreateLinearSweep(lines, SmVector3d(1., 0., 0.), 20., 1, TRUE, FALSE) !=
            SM_SUCCESS) {
            throw std::runtime_error("native stock");
        }
    } else if (
        make.CreateBox(row.size_[0], row.size_[1], row.size_[2], SmAxis2Placement()) !=
        SM_SUCCESS) {
        throw std::runtime_error("native stock");
    }
    SmTArray<SmEdge*> edges, picked;
    stock->GetEdges(edges);
    const auto pick = row.Pick();
    for (unsigned i = 0; i < edges.GetSize(); ++i) {
        double    t, off;
        SmBoolean found = FALSE;
        if (edges[i]->ClosestPoint(SmPoint3d(pick[0], pick[1], pick[2]), found, t, off) ==
                SM_SUCCESS &&
            found && off < 1.e-6) {
            picked.Add(edges[i]);
        }
    }
    if (picked.GetSize() != 1) {
        throw std::runtime_error("native edge selection");
    }
    const auto       p = picked[0]->GetStartVertex()->GetPoint();
    const std::array start{p.x, p.y, p.z};
    if (row.kind_ == 'D') {
        SmEdge *   one = nullptr, *two = nullptr;
        SmVertex*  joint         = nullptr;
        const auto previous      = stock->m_bEditingEnabled;
        stock->m_bEditingEnabled = TRUE;
        const auto split         = stock->MakeVertexSplitEdge(picked[0], 6., one, two, joint);
        stock->m_bEditingEnabled = previous;
        if (split != SM_SUCCESS || !one || !two || !joint ||
            std::abs(joint->GetPoint().z - 6.) > 1.e-10) {
            throw std::runtime_error("native split");
        }
    }
    if ((row.kind_ == 'B' && start[row.axis_] > pick[row.axis_]) != row.reverse_) {
        std::ranges::reverse(row.radii_);
        std::ranges::reverse(row.knots_);
        for (auto& knot : row.knots_) {
            knot = 1. - knot;
        }
    }
    SmBSplineFilletLaw law(Profile(context, row), SmExtent1d(0., 1.));
    if (row.kind_ != 'B') {
        const auto status = Chain(context, *stock, law);
        if (status != SM_SUCCESS) {
            std::cout << " refused " << status;
        } else {
            Measure(*stock);
            if (grid) {
                Grid(*stock, row, sampling, 0., 6.);
                Grid(*stock, row, sampling, 6., 20.);
            }
        }
        return;
    }
    SmFilletExecutive exec(context);
    auto              status = exec.SetFilletParameters(
        stock.get(),
        picked,
        SM_FSG_CIRCULAR,
        SM_FS_VARIABLE_RADIUS,
        row.radii_.front(),
        &law,
        0.,
        0.,
        0.,
        0.);
    if (status == SM_SUCCESS) {
        status = exec.DoFillet();
    }
    if (status != SM_SUCCESS) {
        std::cout << " refused " << status;
        return;
    }
    Measure(*stock);
    if (origins) {
        const std::array shifts{
            SmPoint3d(1., 0., 0.),
            SmPoint3d(0., 1., 0.),
            SmPoint3d(0., 0., 1.),
            SmPoint3d(0., 0., 0.)};
        for (const auto& origin : shifts) {
            std::cout << " |";
            Measure(*stock, origin);
        }
    }
    if (grid) {
        Grid(*stock, row, sampling, 0., row.size_[row.axis_]);
    }
}

}

/**
 * @brief Streams independent native reference values.
 * @param argc Argument count.
 * @param argv Optional --grid, --dense, --midline, --origin or --contacts switch.
 * @return Zero when every query was processed.
 */
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--contacts") {
        SmContext context;
        return Contacts(context);
    }
    const auto option   = argc == 2 ? std::string_view(argv[1]) : std::string_view{};
    const auto sampling = option == "--dense"     ? Sampling::DENSE
                          : option == "--midline" ? Sampling::MIDLINE
                                                  : Sampling::GRID;
    const bool grid     = sampling != Sampling::GRID || option == "--grid";
    const bool origins  = argc == 2 && std::string_view(argv[1]) == "--origin";
    if (argc != 1 && !grid && !origins) {
        return 1;
    }
    SmContext context;
    std::cout << std::setprecision(17);
    Input row;
    while (row.Read()) {
        std::cout << row.id_;
        if (row.kind_ == 'A' || row.kind_ == 'P') {
            Section(context, row);
        } else if (row.kind_ == 'J') {
            Jet(context, row);
        } else {
            if (sampling == Sampling::MIDLINE && row.kind_ != 'C') {
                return 1;
            }
            Round(context, row, grid, origins, sampling);
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
