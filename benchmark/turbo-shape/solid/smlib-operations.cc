/**
 * @file smlib-operations.cc
 * @brief Measures the pinned SMLib boolean and edge editing outputs directly.
 */

#include <StdAfx.h>
#include <SmAxis2Placement.h>
#include <SmBSplineCurve.h>
#include <SmBSplineSurface.h>
#include <SmCylinder.h>
#include <SmPlane.h>
#include <SmBrep.h>
#include <SmEdge.h>
#include <SmEdgeuse.h>
#include <SmFace.h>
#include <SmFaceuse.h>
#include <SmLoopuse.h>
#include <SmRegion.h>
#include <SmLoop.h>
#include <SmFilletExecutive.h>
#include <SmMerge.h>
#include <SmPrimitiveCreation.h>
#include <SmVertex.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <typeinfo>

namespace {
using Clock = std::chrono::steady_clock;

/**
 * @brief Creates one input box with its lower corner at the supplied point.
 * @param context Native allocator.
 * @return Owned input.
 */
std::unique_ptr<SmBrep> ReadBox(SmContext& context) {
    double x, y, z, a, b, h;
    std::cin >> x >> y >> z >> a >> b >> h;
    std::unique_ptr<SmBrep> box(new (context) SmBrep());
    SmPrimitiveCreation     make(box->GetInfiniteRegion());
    if (make.CreateBox(a, b, h, SmAxis2Placement(x, y, z, 1., 0., 0., 0., 1., 0.)) != SM_SUCCESS) {
        throw std::runtime_error("box");
    }
    return box;
}

/**
 * @brief Selects physical edges and runs the original fillet executive.
 * @param context Native allocator.
 * @param body Uninitialized stock.
 * @param kind Fixture family.
 * @param start Optional start time after edge selection.
 * @return True if SMLib accepted the edit.
 */
bool Edit(SmContext& context, SmBrep& body, int kind, Clock::time_point* start = nullptr) {
    double   x, y, z, d, other;
    unsigned n;
    std::cin >> x >> y >> z >> d >> other >> n;
    SmPrimitiveCreation    make(body.GetInfiniteRegion());
    const SmAxis2Placement frame;
    const auto             status =
        kind == 6 || kind == 7 ? make.CreateCylinder(z, x, frame) : make.CreateBox(x, y, z, frame);
    if (status != SM_SUCCESS) {
        throw std::runtime_error("stock");
    }
    SmTArray<SmEdge*> edges, selected;
    body.GetEdges(edges);
    selected.SetSize(n);
    SmTArray<SmFilletSurfaceGeneratorType> sections;
    SmTArray<SmFilletSolverType>           solvers;
    SmTArray<double>                       radii;
    sections.SetSize(n);
    solvers.SetSize(n);
    radii.SetSize(n);
    for (unsigned i = 0; i < n; ++i) {
        double a, b, c, r;
        std::cin >> a >> b >> c >> r;
        const SmPoint3d p(a, b, c);
        double          best = 1.e-6;
        selected[i]          = nullptr;
        for (unsigned j = 0; j < edges.GetSize(); ++j) {
            double    t, dist;
            SmBoolean found = FALSE;
            if (edges[j]->ClosestPoint(p, found, t, dist) == SM_SUCCESS && found && dist < best) {
                best        = dist;
                selected[i] = edges[j];
            }
        }
        if (!selected[i]) {
            throw std::runtime_error("missing edge");
        }
        sections[i] = kind == 0 || kind == 6 ? SM_FSG_LINEAR : SM_FSG_CIRCULAR;
        solvers[i]  = kind == 2 ? SM_FS_CONST_DIST : SM_FS_CONST_RADIUS;
        radii[i]    = kind == 5 ? r : d;
    }
    if (start) {
        *start = Clock::now();
    }
    SmFilletExecutive exec(context);
    return exec.SetFilletParameters(
               &body, selected, sections, solvers, radii, nullptr, 0., 0., 0., 0.) == SM_SUCCESS &&
           exec.DoFillet() == SM_SUCCESS;
}

/**
 * @brief Emits the original ordered edge strings and orientations for every seed.
 * @param body Edited reference body.
 */
void Chains(SmBrep& body) {
    SmTArray<SmEdge*> edges;
    body.GetEdges(edges);
    std::cout << edges.GetSize();
    for (unsigned i = 0; i < edges.GetSize(); ++i) {
        for (auto* v : {edges[i]->GetStartVertex(), edges[i]->GetEndVertex()}) {
            const auto p = v->GetPoint();
            std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
        }
    }
    for (unsigned i = 0; i < edges.GetSize(); ++i) {
        SmTArray<SmEdge*>      list;
        SmTArray<SmOrientType> senses;
        if (edges[i]->FindTangentEdgeString(.5, list, senses) != SM_SUCCESS ||
            list.GetSize() != senses.GetSize()) {
            throw std::runtime_error("SMLib tangent string");
        }
        std::cout << ' ' << list.GetSize();
        for (unsigned j = 0; j < list.GetSize(); ++j) {
            unsigned k = 0;
            while (k < edges.GetSize() && edges[k] != list[j]) {
                ++k;
            }
            std::cout << ' ' << (senses[j] == SM_OT_SAME ? 1 : -1) * (int(k) + 1);
        }
    }
    std::cout << '\n';
}

/**
 * @brief Samples the generated B-spline chamfers, excluding stock planes and cylinder.
 * @param body Reference output for a circular linear fillet.
 */
void Profiles(SmBrep& body) {
    SmTArray<SmFace*> faces;
    body.GetFaces(faces);
    for (unsigned i = 0; i < faces.GetSize(); ++i) {
        const auto* surface = faces[i]->GetSurface();
        if (typeid(*surface) != typeid(SmBSplineSurface)) {
            continue;
        }
        const auto& spline = static_cast<const SmBSplineSurface&>(*surface);
        std::cout << spline.GetDegree(SM_SP_U) << ' ' << spline.GetDegree(SM_SP_V) << ' '
                  << spline.GetNumberControlPoints(SM_SP_U) << ' '
                  << spline.GetNumberControlPoints(SM_SP_V) << ' ' << int(spline.IsRational() != 0)
                  << ' ';
        const auto domain = faces[i]->GetUVDomain();
        for (int j = 0; j <= 128; ++j) {
            for (int k = 0; k <= 8; ++k) {
                SmVector3d p;
                const auto uv = domain.Evaluate(j / 128., k / 8.);
                if (surface->Evaluate(uv, 0, 0, true, true, false, &p, false) != SM_SUCCESS) {
                    throw std::runtime_error("chamfer profile evaluation");
                }
                std::cout << p.x << ' ' << p.y << ' ' << p.z << ' ';
            }
        }
    }
    std::cout << '\n';
}

/**
 * @brief Writes one complete spatial or parameter curve in increasing edge order.
 * @param curve Cubic spline from a finished body.
 */
void WriteCurve(const SmBSplineCurve& curve) {
    SmTArray<double> knots;
    if (curve.GetKnotsAll(knots) != SM_SUCCESS || curve.GetDegree() != 3 ||
        knots.GetSize() != curve.GetNumberControlPoints() + 4) {
        throw std::runtime_error("trim knots");
    }
    std::cout << ' ' << curve.GetNumberControlPoints();
    for (unsigned i = 0; i < knots.GetSize(); ++i) {
        std::cout << ' ' << knots[i];
    }
    for (unsigned i = 0; i < curve.GetNumberControlPoints(); ++i) {
        SmPoint3d p;
        double    w;
        if (curve.GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL, i, p, w) != SM_SUCCESS) {
            throw std::runtime_error("trim poles");
        }
        std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z << ' ' << w;
    }
}

/**
 * @brief Reads the actual post-stitch spatial and support curves, skipping the mate use.
 * @param body Finished chamfered cylinder.
 */
void Trims(SmBrep& body) {
    SmTArray<SmEdge*> edges;
    body.GetEdges(edges);
    if (!body.IsManifoldSolid()) {
        throw std::runtime_error("open reference");
    }
    for (unsigned k = 0; k < edges.GetSize(); ++k) {
        auto* edge = edges[k];
        if (edge->GetCurve()->GetDegree() != 3) {
            continue;
        }
        SmTArray<SmEdgeuse*> uses;
        edge->GetEdgeuses(uses);
        unsigned count = 0;
        for (unsigned j = 0; j < uses.GetSize(); ++j) {
            auto*       use = uses[j];
            const auto* uv  = use->GetUVTrimCurve();
            if (use->GetOrientation() != SM_OT_SAME || !uv || uv->GetDegree() != 3) {
                continue;
            }
            const auto& surface = *use->GetFace()->GetSurface();
            const bool  wall    = typeid(surface) == typeid(SmCylinder);
            if (!wall && typeid(surface) != typeid(SmPlane)) {
                throw std::runtime_error("unexpected rim support");
            }
            const auto       range = edge->GetInterval();
            SmTArray<double> knots;
            if (uv->GetKnots(knots) != SM_SUCCESS || knots.GetSize() < 2 ||
                knots[0] != range.GetMin() || knots[knots.GetSize() - 1] != range.GetMax()) {
                throw std::runtime_error("trim domain");
            }
            double peak = 0.;
            for (unsigned i = 1; i < knots.GetSize(); ++i) {
                for (double f : {0., .5, .17, .83, .33, .67, 1.}) {
                    const double t = std::lerp(knots[i - 1], knots[i], f);
                    const double u = (t - range.GetMin()) / (range.GetMax() - range.GetMin());
                    SmPoint3d    p, q, xyz;
                    if (use->NormalizedEvaluate(u, TRUE, p) != SM_SUCCESS ||
                        use->NormalizedEvaluate(u, FALSE, xyz) != SM_SUCCESS ||
                        surface.EvaluatePoint({p.x, p.y}, q) != SM_SUCCESS ||
                        !std::isfinite(q.DistanceBetween(xyz))) {
                        throw std::runtime_error("trim lift");
                    }
                    peak = std::max(peak, q.DistanceBetween(xyz));
                }
            }
            std::cout << (wall ? "wall " : "cap ") << double(SmTol::GetZoneTol3d(edge)) << ' '
                      << peak;
            WriteCurve(dynamic_cast<const SmBSplineCurve&>(*edge->GetCurve()));
            WriteCurve(*uv);
            std::cout << ' ';
            ++count;
        }
        if (count != 1) {
            throw std::runtime_error("trim incidence");
        }
    }
    std::cout << '\n';
}

/**
 * @brief Emits all eight triples without shifting or converting to central moments.
 * @param area Surface area.
 * @param volume Z flux.
 * @param moments Native results relative to world zero.
 */
void WriteIntegrals(double area, double volume, const SmTArray<SmVector3d>& moments) {
    if (moments.GetSize() < 8) {
        throw std::runtime_error("missing moments");
    }
    std::cout << ' ' << area << ' ' << volume;
    for (unsigned j = 0; j < 8; ++j) {
        std::cout << ' ' << moments[j].x << ' ' << moments[j].y << ' ' << moments[j].z;
    }
}

/**
 * @brief Emits the untouched integration inputs for a single native quarter cylinder.
 * @param face Trimmed support in the finished solid.
 * @param use Material-side use controlling the flux sign.
 * @param net Rational cylinder in its original coordinates.
 * @param curves Oriented boundary in the actual summation order.
 * @param estimate Area used only for integration error control.
 */
void WriteSupport(
    SmFace&                          face,
    SmFaceuse&                       use,
    const SmBSplineSurface&          net,
    const SmTArray<SmBSplineCurve*>& curves,
    double                           estimate) {
    SmExtent3d bounds;
    ULONG      nu, nv;
    double *   u, *v;
    if (face.CalculateBoundingBox(bounds) != SM_SUCCESS ||
        net.GetKnotsPointers(nu, nv, u, v) != SM_SUCCESS || nu != 6 || nv != 4) {
        throw std::runtime_error("invalid native support");
    }
    const double distance = bounds.MinimumDistance(SmExtent3d(SmPoint3d(0., 0., 0.)));
    std::cout << curves.GetSize() << ' ' << (use.GetOrientation() == SM_OT_SAME) << ' '
              << face.GetUVDomain().GetMin().y << ' ' << estimate << ' ' << distance;
    for (unsigned i = 0; i < nu; ++i) {
        std::cout << ' ' << u[i];
    }
    for (unsigned i = 0; i < nv; ++i) {
        std::cout << ' ' << v[i];
    }
    for (unsigned j = 0; j < 2; ++j) {
        for (unsigned i = 0; i < 3; ++i) {
            SmPoint3d p;
            double    w;
            if (net.GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL, i, j, p, w) != SM_SUCCESS) {
                throw std::runtime_error("invalid quarter control");
            }
            std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z << ' ' << w;
        }
    }
    for (unsigned i = 0; i < curves.GetSize(); ++i) {
        const auto&      curve = *curves[i];
        SmTArray<double> knots;
        const auto       n = curve.GetNumberControlPoints();
        if (curve.GetKnotsAll(knots) != SM_SUCCESS ||
            knots.GetSize() != n + curve.GetDegree() + 1) {
            throw std::runtime_error("invalid integration knots");
        }
        std::cout << ' ' << curve.GetDegree() << ' ' << n;
        for (unsigned j = 0; j < knots.GetSize(); ++j) {
            std::cout << ' ' << knots[j];
        }
        for (unsigned j = 0; j < n; ++j) {
            SmPoint3d p;
            double    w;
            if (curve.GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL, j, p, w) != SM_SUCCESS) {
                throw std::runtime_error("invalid integration control");
            }
            std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z << ' ' << w;
        }
    }
    std::cout << ' ';
}

/**
 * @brief Measures every property combination on one reference face.
 * @param face Finished trimmed surface.
 * @param use Non-void orientation.
 * @param estimate Error control scale for the entire box.
 */
void WriteSelections(SmFace& face, SmFaceuse& use, double estimate) {
    for (unsigned mask = 0; mask <= 65; ++mask) {
        double               area = 0., volume = 0.;
        SmTArray<SmVector3d> moments;
        const auto           result = face.ComputePreciseProperties(
            use.GetOrientation(),
            1.e-9,
            SmPoint3d(0., 0., 0.),
            estimate,
            0.,
            area,
            volume,
            moments,
            mask);
        if (mask == 0 || mask > SM_PPF_ALL) {
            if (result != SM_ERR_INVALID_INPUT) {
                throw std::runtime_error("invalid property mask accepted");
            }
        } else if (result != SM_SUCCESS) {
            throw std::runtime_error("reference property selection failed");
        }
        std::cout << ' ' << mask << ' ' << (result == SM_SUCCESS);
        if (result == SM_SUCCESS) {
            WriteIntegrals(area, volume, moments);
        }
    }
    std::cout << ' ';
}

/**
 * @brief Emits native cone nets, oriented parameter cubics and all 26 face integrals.
 * @param body Original finished box with an unequal-radius fillet pair.
 * @param mode Select the complete chart, unmodified inputs or property groups.
 */
void MitreCharts(SmBrep& body, std::string_view mode) {
    SmExtent3d box;
    if (!body.IsManifoldSolid() || body.CalculateBoundingBox(box) != SM_SUCCESS) {
        throw std::runtime_error("mitre reference");
    }
    const auto        size = box.GetSize();
    const double      side = std::max({size.x, size.y, size.z});
    SmTArray<SmFace*> faces;
    body.GetFaces(faces);
    unsigned count = 0;
    for (auto* face : faces) {
        const auto* surface = face->GetSurface();
        if (typeid(*surface) == typeid(SmPlane)) {
            continue;
        }
        const auto& net = dynamic_cast<const SmBSplineSurface&>(*surface);
        auto*       use = face->GetUpwardFaceuse();
        if (use->GetRegion()->IsVoid()) {
            use = use->GetMate();
        }
        if (net.GetNumberControlPoints(SM_SP_U) != 3 || net.GetNumberControlPoints(SM_SP_V) != 2 ||
            use->GetRegion()->IsVoid() || !use->GetMate()->GetRegion()->IsVoid()) {
            throw std::runtime_error("unexpected quarter cylinder");
        }
        SmTArray<ULONG>               loops;
        SmTArray<SmBSplineCurve*>     trims;
        SmObjsDelete<SmBSplineCurve*> cleanup(&trims);
        if (face->CreateOrientedTrimBoundary(*body.GetContext(), true, true, loops, trims) !=
                SM_SUCCESS ||
            loops.GetSize() != 1) {
            throw std::runtime_error("mitre loop");
        }
        if (mode == "--mitre-groups") {
            std::cout << trims.GetSize();
            WriteSelections(*face, *use, side * side / 100.);
            ++count;
            continue;
        }
        if (mode == "--mitre-supports") {
            WriteSupport(*face, *use, net, trims, side * side / 100.);
            ++count;
            continue;
        }
        const auto domain = face->GetUVDomain();
        std::cout << trims.GetSize() << ' ' << domain.GetMin().y << ' ' << domain.GetMax().y;
        for (unsigned v = 0; v < 2; ++v) {
            for (unsigned u = 0; u < 3; ++u) {
                SmPoint3d p;
                double    w;
                if (net.GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL, u, v, p, w) != SM_SUCCESS) {
                    throw std::runtime_error("cone poles");
                }
                std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z << ' ' << w;
            }
        }
        unsigned cubics = 0;
        for (const auto* curve : trims) {
            if (curve->GetDegree() == 3) {
                ++cubics;
                WriteCurve(*curve);
            }
        }
        double               area, volume;
        SmTArray<SmVector3d> moments;
        if (cubics != 1 || face->ComputePreciseProperties(
                               use->GetOrientation(),
                               1.e-9,
                               SmPoint3d(0., 0., 0.),
                               side * side / 100.,
                               0.,
                               area,
                               volume,
                               moments) != SM_SUCCESS) {
            throw std::runtime_error("mitre integrals");
        }
        WriteIntegrals(area, volume, moments);
        std::cout << ' ';
        ++count;
    }
    if (count != 2) {
        throw std::runtime_error("expected both fillets");
    }
    std::cout << '\n';
}

/**
 * @brief Measures a finished cylinder both as a body and as individual outward faces.
 * @param body Original SMLib result.
 * @param timing Measure only the ruled faces, emitting their own integral records.
 */
void Integrals(SmBrep& body, bool timing) {
    SmExtent3d        box;
    SmTArray<SmFace*> faces;
    body.GetFaces(faces);
    if (!body.IsManifoldSolid() || body.CalculateBoundingBox(box) != SM_SUCCESS) {
        throw std::runtime_error("mass reference");
    }
    const auto           size     = box.GetSize();
    const auto           side     = std::max({size.x, size.y, size.z});
    const double         estimate = side * side / 100.;
    const SmPoint3d      origin(0., 0., 0.);
    SmTArray<SmVector3d> moments;
    double               area, volume, mass;
    if (timing) {
        using Clock = std::chrono::steady_clock;
        std::cout << estimate;
        for (unsigned j = 0; j < faces.GetSize(); ++j) {
            const auto* surface = faces[j]->GetSurface();
            if (typeid(*surface) != typeid(SmBSplineSurface)) {
                continue;
            }
            const auto start  = Clock::now();
            const auto status = faces[j]->ComputePreciseProperties(
                SM_OT_OPPOSITE, 1.e-9, origin, estimate, 0., area, volume, moments);
            const auto elapsed = Clock::now() - start;
            if (status != SM_SUCCESS) {
                throw std::runtime_error("timed face");
            }
            std::cerr << std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count()
                      << '\n';
            WriteIntegrals(area, volume, moments);
        }
        std::cout << '\n';
        return;
    }
    if (body.ComputePreciseProperties(
            1.e-9, origin, SmMassPropertyBehavior(), area, volume, mass, moments) != SM_SUCCESS ||
        mass != volume) {
        throw std::runtime_error("solid integrals");
    }
    std::cout << faces.GetSize() << ' ' << estimate;
    WriteIntegrals(area, volume, moments);
    for (unsigned j = 0; j < faces.GetSize(); ++j) {
        if (faces[j]->ComputePreciseProperties(
                SM_OT_OPPOSITE, 1.e-9, origin, estimate, 0., area, volume, moments) != SM_SUCCESS) {
            throw std::runtime_error("face integrals");
        }
        WriteIntegrals(area, volume, moments);
    }
    std::cout << '\n';
}

/**
 * @brief Emits native incidence counts and precise properties without analytic corrections.
 * @param b Native operation result.
 * @param kind Fixture family for additional edge and loop measurements.
 * @param shell Includes native per-edge zones and directed UV and space samples.
 * @param start Optional post-selection time for measuring through precise properties.
 * @param countsOnly Stop after the native manifold check without requesting mass integration.
 * @param mitre Include outward face cycles and the cubic between unequal fillets.
 */
void Print(
    SmBrep&                  b,
    int                      kind       = -1,
    bool                     shell      = false,
    const Clock::time_point* start      = nullptr,
    bool                     countsOnly = false,
    bool                     mitre      = false) {
    SmTArray<SmFace*>   f;
    SmTArray<SmEdge*>   e;
    SmTArray<SmVertex*> v;
    b.GetFaces(f);
    b.GetEdges(e);
    b.GetVertices(v);
    if (!f.GetSize()) {
        std::cout << "empty\n";
        return;
    }
    if (!b.IsManifoldSolid()) {
        std::cout << "nonmanifold\n";
        return;
    }
    if (countsOnly) {
        std::cout << v.GetSize() << ' ' << e.GetSize() << ' ' << f.GetSize() << '\n';
        return;
    }
    double               area, volume, mass;
    SmTArray<SmVector3d> moments;
    if (b.ComputePreciseProperties(
            1.e-9, SmPoint3d(0., 0., 0.), SmMassPropertyBehavior(), area, volume, mass, moments) !=
            SM_SUCCESS ||
        moments.GetSize() < 5 || mass <= 0.) {
        std::cout << "mass\n";
        return;
    }
    if (start) {
        const auto elapsed = Clock::now() - *start;
        std::cerr << std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count() << '\n';
    }
    std::cout << v.GetSize() << ' ' << e.GetSize() << ' ' << f.GetSize() << ' ' << area << ' '
              << volume;
    for (unsigned j = 0; j < 3; ++j) {
        std::cout << ' ' << moments[4][j] / mass;
    }
    if (mitre || kind == 6 || kind == 7) {
        for (unsigned j = 0; j < v.GetSize(); ++j) {
            const auto p = v[j]->GetPoint();
            std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
        }
        for (unsigned j = 0; j < e.GetSize(); ++j) {
            for (auto* vertex : {e[j]->GetStartVertex(), e[j]->GetEndVertex()}) {
                unsigned k = 0;
                while (k < v.GetSize() && v[k] != vertex) {
                    ++k;
                }
                std::cout << ' ' << k;
            }
        }
        for (unsigned j = 0; j < f.GetSize(); ++j) {
            SmTArray<SmEdgeuse*> uses;
            if (mitre) {
                auto* face = f[j]->GetUpwardFaceuse();
                if (face->GetRegion()->IsVoid() == face->GetMate()->GetRegion()->IsVoid()) {
                    throw std::runtime_error("missing exterior");
                }
                SmTArray<SmLoopuse*> loops;
                (face->GetRegion()->IsVoid() ? face : face->GetMate())->GetLoopuses(loops);
                if (loops.GetSize() != 1) {
                    throw std::runtime_error("unexpected mitre hole");
                }
                loops[0]->GetEdgeuses(uses);
            } else {
                SmTArray<SmLoop*> loops;
                f[j]->GetLoops(loops);
                if (loops.GetSize() != 1) {
                    throw std::runtime_error("unexpected rim hole");
                }
                loops[0]->GetEdgeuses(uses);
            }
            std::cout << ' ' << uses.GetSize();
            for (unsigned u = 0; u < uses.GetSize(); ++u) {
                unsigned k = 0;
                while (k < e.GetSize() && e[k] != uses[u]->GetEdge()) {
                    ++k;
                }
                std::cout << ' '
                          << (uses[u]->GetOrientation() == SM_OT_SAME ? 1 : -1) * (int(k) + 1);
            }
        }
    }
    if (mitre) {
        unsigned count = 0;
        for (auto* edge : e) {
            const auto* curve = dynamic_cast<const SmBSplineCurve*>(edge->GetCurve());
            if (curve && curve->GetDegree() == 3) {
                ++count;
                WriteCurve(*curve);
            }
        }
        if (count != 1) {
            throw std::runtime_error("expected one mitre");
        }
    }
    if (shell) {
        for (unsigned j = 0; j < e.GetSize(); ++j) {
            std::cout << ' ' << double(SmTol::GetZoneTol3d(e[j]));
        }
        for (unsigned j = 0; j < f.GetSize(); ++j) {
            SmTArray<SmLoop*> loops;
            f[j]->GetLoops(loops);
            SmTArray<SmEdgeuse*> uses;
            loops[0]->GetEdgeuses(uses);
            for (unsigned u = 0; u < uses.GetSize(); ++u) {
                for (double t : {0., .173, .5, .831, 1.}) {
                    SmPoint3d uv, p, q;
                    if (uses[u]->NormalizedEvaluate(t, TRUE, uv) != SM_SUCCESS ||
                        uses[u]->NormalizedEvaluate(t, FALSE, p) != SM_SUCCESS ||
                        f[j]->GetSurface()->EvaluatePoint({uv.x, uv.y}, q) != SM_SUCCESS) {
                        throw std::runtime_error("rim use evaluation");
                    }
                    std::cout << ' ' << uv.x << ' ' << uv.y << ' ' << p.x << ' ' << p.y << ' '
                              << p.z << ' ' << q.x << ' ' << q.y << ' ' << q.z;
                }
            }
        }
    }
    if (kind == 0) {
        for (unsigned j = 0; j < e.GetSize(); ++j) {
            for (auto* vtx : {e[j]->GetStartVertex(), e[j]->GetEndVertex()}) {
                const auto p = vtx->GetPoint();
                std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
            }
        }
    }
    std::cout << '\n';
}

}

/**
 * @brief Runs binary box operations and supported fillet configurations.
 * @param argc Argument count.
 * @param argv Optional topology, tangent or chamfer profile comparison.
 * @return Nonzero on invalid input.
 */
int main(int argc, char** argv) {
    const std::string_view mode = argc == 2 ? argv[1] : "";
    SmContext              context;
    std::cout << std::setprecision(17);
    int id, kind;
    while (std::cin >> id >> kind) {
        std::cout << id << ' ';
        if (kind < 10) {
            std::unique_ptr<SmBrep> body(new (context) SmBrep());
            Clock::time_point       start;
            auto*                   timer = mode == "--time-rim-shell" ? &start : nullptr;
            if (Edit(context, *body, kind, timer)) {
                if (mode == "--mitre-charts" || mode == "--mitre-supports" ||
                    mode == "--mitre-groups") {
                    MitreCharts(*body, mode);
                } else if (mode == "--integrals" || mode == "--time-integrals") {
                    Integrals(*body, mode == "--time-integrals");
                } else if (mode == "--trims") {
                    Trims(*body);
                } else if (mode == "--profiles") {
                    Profiles(*body);
                } else if (mode == "--chains") {
                    Chains(*body);
                } else {
                    Print(
                        *body,
                        kind,
                        mode == "--rim-shell" || timer,
                        timer,
                        mode == "--fillet-topology",
                        kind == 5 && mode == "--mitres");
                }
            } else {
                std::cout << "refused\n";
            }
            continue;
        }
        int n;
        std::cin >> n;
        if (kind < 10 || kind > 13 || n < 1) {
            return 2;
        }
        const auto op      = kind == 12   ? SM_BO_DIFFERENCE
                             : kind == 13 ? SM_BO_INTERSECTION
                                          : SM_BO_UNION;
        auto       stock   = ReadBox(context);
        bool       success = true;
        for (int j = 1; j < n; ++j) {
            auto next = ReadBox(context);
            if (!success) {
                continue;
            }
            SmMerge merge(context, stock.get(), next.release());
            SmBrep* out = nullptr;
            success     = merge.ManifoldBoolean(op, out) == SM_SUCCESS;
            if (success && out != stock.get()) {
                throw std::runtime_error("ownership");
            }
        }
        if (success) {
            Print(*stock);
        } else {
            std::cout << "refused\n";
        }
    }
    return 0;
}
