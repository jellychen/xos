/**
 * @file bridge-smlib.cc
 * @brief Runs the unmodified NVIDIA surface bridge on the top edges of two native boxes.
 */
#include <StdAfx.h>
#include <SmAxis2Placement.h>
#include <SmBSplineCurve.h>
#include <SmBSplineSurface.h>
#include <SmBrep.h>
#include <SmEdge.h>
#include <SmFace.h>
#include <SmPrimitiveCreation.h>
#include <SmPlane.h>
#include <SmVertex.h>
#include <array>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string_view>

namespace {

/**
 * @brief Checks every status outside the bridge itself.
 * @param valid Success predicate.
 */
void Require(bool valid) {
    if (!valid) {
        throw std::runtime_error("Invalid native bridge query");
    }
}

/**
 * @brief Builds a box, identifies the actual top edge and orients its line over the unit interval.
 * @param box New native body.
 * @param context Object allocator.
 * @param p Lower station of the top edge.
 * @param length Length along the rail.
 * @param axis Zero for a gap along X, one for Y.
 * @param maximum Whether the rail is on the far wall.
 * @param curve Receives a unit-parameter line through the physical edge endpoints.
 * @param normal Receives the native support normal.
 * @param frameAxes Orthogonal axes for an optional inclined box.
 * @param support Whether to output the physical input before bridging.
 * @return Top face support owned by the box.
 */
SmSurface* Top(
    SmBrep&                          box,
    SmContext&                       context,
    SmPoint3d                        p,
    double                           length,
    unsigned                         axis,
    bool                             maximum,
    std::unique_ptr<SmBSplineCurve>& curve,
    SmVector3d&                      normal,
    const std::array<SmVector3d, 2>* frameAxes = nullptr,
    bool                             support   = false) {
    const double     offset = maximum ? 3. : 0.;
    SmAxis2Placement frame(
        p.x - (axis ? 0. : offset), p.y - (axis ? offset : 0.), p.z - 2., 1., 0., 0., 0., 1., 0.);
    SmPoint3d  q(p.x + (axis ? length : 0.), p.y + (axis ? 0. : length), p.z);
    SmVector3d up(0., 0., 1.);
    if (frameAxes) {
        const auto& [u, v] = *frameAxes;
        up                 = u * v;
        Require(!maximum && !axis && up.Unitize() == SM_SUCCESS);
        frame = SmAxis2Placement(
            p.x - 2. * up.x, p.y - 2. * up.y, p.z - 2. * up.z, u.x, u.y, u.z, v.x, v.y, v.z);
        q = SmPoint3d(p.x + length * v.x, p.y + length * v.y, p.z + length * v.z);
    }
    SmPrimitiveCreation make(box.GetInfiniteRegion());
    Require(make.CreateBox(axis ? length : 3., axis ? 3. : length, 2., frame) == SM_SUCCESS);

    SmTArray<SmFace*> faces;
    box.GetFaces(faces);
    for (auto* face : faces) {
        SmTArray<SmVertex*> verts;
        face->GetVertices(verts);
        bool top = verts.GetSize() == 4;
        for (auto* v : verts) {
            const SmVector3d d(p, v->GetPoint());
            top = top && std::abs(up.x * d.x + up.y * d.y + up.z * d.z) < 1.e-9;
        }
        if (!top) {
            continue;
        }
        SmTArray<SmEdge*> edges;
        face->GetEdges(edges);
        for (auto* edge : edges) {
            SmVertex *start = nullptr, *finish = nullptr;
            edge->GetVertices(start, finish);
            if (!start || !finish) {
                continue;
            }
            if (start->GetPoint().DistanceBetween(p) > 1.e-9) {
                std::swap(start, finish);
            }
            if (start->GetPoint().DistanceBetween(p) > 1.e-9 ||
                finish->GetPoint().DistanceBetween(q) > 1.e-9) {
                continue;
            }
            SmBSplineCurve* line = nullptr;
            Require(
                SmBSplineCurve::CreateLineSegment(
                    context, 3, start->GetPoint(), finish->GetPoint(), line) == SM_SUCCESS &&
                line);
            curve.reset(line);
            SmExtent1d unit(0., 1.);
            Require(line->EditParameterization(unit, FALSE) == SM_SUCCESS);
            auto*      surf  = face->GetSurface();
            const auto range = surf->GetNaturalUVDomain();
            const auto lo = range.GetMin(), hi = range.GetMax();
            SmVector3d jet[4];
            Require(
                surf->Evaluate(
                    SmPoint2d(.5 * (lo.x + hi.x), .5 * (lo.y + hi.y)),
                    1,
                    1,
                    FALSE,
                    FALSE,
                    TRUE,
                    jet,
                    FALSE) == SM_SUCCESS);
            if (support) {
                for (auto point : {start->GetPoint(), finish->GetPoint()}) {
                    std::cout << ' ' << point.x << ' ' << point.y << ' ' << point.z;
                }
                for (auto d : {jet[2], jet[1]}) {
                    std::cout << ' ' << d.x << ' ' << d.y << ' ' << d.z;
                }
            }
            normal = jet[2] * jet[1];
            Require(
                normal.Unitize() == SM_SUCCESS &&
                std::abs(up.x * normal.x + up.y * normal.y + up.z * normal.z) > .999999);
            return surf;
        }
    }
    throw std::runtime_error("Native top edge missing");
}

/**
 * @brief Writes one original tensor, normalizing its parameter domain for comparisons.
 * @param surface Native result.
 * @param start Original first rail station.
 * @param axis Direction of the bridge gap.
 */
void Sample(SmBSplineSurface& surface, SmPoint3d start, unsigned axis) {
    const auto box = surface.GetNaturalUVDomain();
    const auto lo = box.GetMin(), hi = box.GetMax();
    SmPoint3d  corner, opposite;
    Require(
        surface.EvaluatePoint(lo, corner) == SM_SUCCESS && corner.DistanceBetween(start) < 1.e-7);
    Require(surface.EvaluatePoint(SmPoint2d(hi.x, lo.y), opposite) == SM_SUCCESS);
    const bool transverseU = std::abs(axis ? opposite.y - start.y : opposite.x - start.x) > 1.e-7;
    const auto along       = transverseU ? SM_SP_V : SM_SP_U;
    const auto across      = transverseU ? SM_SP_U : SM_SP_V;
    std::cout << " ok " << surface.GetDegree(along) << ' ' << surface.GetDegree(across) << ' '
              << surface.GetNumberControlPoints(along) << ' '
              << surface.GetNumberControlPoints(across) << ' ' << int(transverseU);
    const auto scale = transverseU ? hi.x - lo.x : hi.y - lo.y;
    for (unsigned i = 0; i <= 8; ++i) {
        for (unsigned j = 0; j <= 8; ++j) {
            const auto      u = (transverseU ? j : i) / 8., v = (transverseU ? i : j) / 8.;
            const SmPoint2d uv(lo.x + u * (hi.x - lo.x), lo.y + v * (hi.y - lo.y));
            SmVector3d      jet[16];
            Require(surface.Evaluate(uv, 3, 3, u == 1., v == 1., TRUE, jet, FALSE) == SM_SUCCESS);
            const unsigned degree = (j == 0 || j == 8) ? 3 : 0;
            for (unsigned k = 0; k <= degree; ++k) {
                const auto p = jet[transverseU ? k * 4 : k] * std::pow(scale, int(k));
                std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
            }
        }
    }
}

/**
 * @brief Prints original knots and Euclidean control points in increasing station order.
 * @param surface Original tensor with the first boundary at minimum V.
 */
void Net(SmBSplineSurface& surface) {
    for (auto axis : {SM_SP_U, SM_SP_V}) {
        SmTArray<double> knots;
        SmTArray<ULONG>  multiplicity;
        Require(surface.GetKnots(axis, knots, &multiplicity) == SM_SUCCESS);
        std::cout << "\n" << (axis == SM_SP_U ? "U" : "V");
        for (ULONG i = 0; i < knots.GetSize(); ++i) {
            for (ULONG j = 0; j < multiplicity[i]; ++j) {
                std::cout << ' ' << knots[i];
            }
        }
    }
    for (ULONG i = 0; i < surface.GetNumberControlPoints(SM_SP_U); ++i) {
        std::cout << "\nP " << i;
        for (ULONG j = 0; j < surface.GetNumberControlPoints(SM_SP_V); ++j) {
            SmPoint3d c;
            double    weight;
            Require(
                surface.GetControlPoint(SM_CP_EUCLIDIAN_RATIONAL, i, j, c, weight) == SM_SUCCESS &&
                weight == 1.);
            std::cout << ' ' << c.x << ' ' << c.y << ' ' << c.z;
        }
    }
}

/**
 * @brief Builds the terminal input without a second box for an isolated solve.
 * @param context Native object allocator.
 * @param data Physical endpoints and support derivatives before bridging.
 * @param curve Receives normalized line.
 * @param normal Receives oriented plane normal.
 * @return Support plane owned by the caller.
 */
std::unique_ptr<SmPlane> Replay(
    SmContext&                       context,
    const std::array<SmVector3d, 4>& data,
    std::unique_ptr<SmBSplineCurve>& curve,
    SmVector3d&                      normal) {
    const auto& [a, b, u, v] = data;
    const SmPoint3d  p(a.x, a.y, a.z), q(b.x, b.y, b.z);
    SmAxis2Placement axes(p, u, v);
    SmPlane*         plane = nullptr;
    Require(SmPlane::CreateCanonical(context, axes, plane) == SM_SUCCESS && plane);
    std::unique_ptr<SmPlane> source(plane);
    const SmExtent2d         domain(SmPoint2d(0., 0.), SmPoint2d(3., p.DistanceBetween(q)));
    Require(source->AdjustSTEPUVDomain(domain) == SM_SUCCESS);
    SmVector3d jet[4];
    Require(
        source->Evaluate(SmPoint2d(0., 0.), 1, 1, FALSE, FALSE, TRUE, jet, FALSE) == SM_SUCCESS);
    Require(
        jet[2].x == u.x && jet[2].y == u.y && jet[2].z == u.z && jet[1].x == v.x &&
        jet[1].y == v.y && jet[1].z == v.z);
    normal = jet[2] * jet[1];
    Require(normal.Unitize() == SM_SUCCESS);
    SmBSplineCurve* line = nullptr;
    Require(SmBSplineCurve::CreateLineSegment(context, 3, p, q, line) == SM_SUCCESS && line);
    curve.reset(line);
    SmExtent1d unit(0., 1.);
    Require(curve->EditParameterization(unit, FALSE) == SM_SUCCESS);
    return source;
}

/**
 * @brief Builds a standard equal-order bridge from the two native top faces.
 * @param context Native object allocator.
 * @param order Contact order for both sides.
 * @param count Number of sampled stations including endpoints.
 * @param axis Direction across the gap.
 * @param p Start of first rail.
 * @param a First rail length.
 * @param q Start of second rail.
 * @param b Second rail length.
 * @param frameAxes Optional orientation of second stock.
 * @param replay Actual input to the local solver for isolated reference evaluation.
 * @param support Whether to output the physical input before bridging.
 * @param net Whether to dump the whole non-rational tensor.
 */
void Solve(
    SmContext&                       context,
    unsigned                         order,
    unsigned                         count,
    unsigned                         axis,
    SmPoint3d                        p,
    double                           a,
    SmPoint3d                        q,
    double                           b,
    const std::array<SmVector3d, 2>* frameAxes,
    const std::array<SmVector3d, 4>* replay,
    bool                             support,
    bool                             net) {
    std::unique_ptr<SmBrep>         boxA(new (context) SmBrep()), boxB(new (context) SmBrep());
    std::unique_ptr<SmBSplineCurve> curveA, curveB;
    SmVector3d                      normalA, normalB;
    const bool                      plus  = axis ? q.y > p.y : q.x > p.x;
    auto*                           first = Top(*boxA, context, p, a, axis, plus, curveA, normalA);
    auto        source = replay ? Replay(context, *replay, curveB, normalB) : nullptr;
    const auto* last =
        source ? source.get()
               : Top(*boxB, context, q, b, axis, !plus, curveB, normalB, frameAxes, support);
    if (support) {
        return;
    }
    const auto right = [&](SmVector3d n) { return ((axis == 0) == (n.z > 0.)) == plus; };
    const auto off = right(normalA), in = right(normalB);
    std::cout << ' ' << normalA.z << ' ' << normalB.z << ' ' << int(off) << ' ' << int(in);
    SmDerivSurfDefinition settings;
    settings.m_lNumSamples = count - 1;
    settings.m_eCurvatureType =
        std::array{SM_CT_NO_CURVATURE, SM_CT_G2_FROM_SURFACE, SM_CT_G3_FROM_SURFACE}.at(order - 1);
    auto       intervalA = curveA->GetNaturalInterval(), intervalB = curveB->GetNaturalInterval();
    SmSurface* out    = nullptr;
    const auto status = first->CreateBlendSurface(
        context, *curveA, intervalA, off, *last, *curveB, intervalB, in, 0., &settings, out);
    std::unique_ptr<SmSurface> result(out);
    if (status != SM_SUCCESS || !out) {
        std::cout << " refused " << status;
        return;
    }
    if (net) {
        Net(*static_cast<SmBSplineSurface*>(out));
    } else {
        Sample(*static_cast<SmBSplineSurface*>(out), p, axis);
    }
}

}

/**
 * @brief Processes one native pair per row.
 * @param argc Argument count.
 * @param argv Optional --net, --skew, --replay and --support flags.
 * @return Zero for a complete input.
 */
int main(int argc, char** argv) {
    bool net = false, skew = false, support = false, replay = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view option = argv[i];
        if (option == "--replay") {
            replay = true;
        } else if (option == "--support") {
            support = true;
        } else if (option == "--net") {
            net = true;
        } else if (option == "--skew") {
            skew = true;
        } else {
            return 1;
        }
    }
    SmContext context;
    std::cout << std::setprecision(17);
    unsigned  id, order, count, axis;
    SmPoint3d p, q;
    double    a, b;
    while (std::cin >> id) {
        if (!(std::cin >> order >> count >> axis >> p.x >> p.y >> p.z >> a >> q.x >> q.y >> q.z >>
              b)) {
            return 1;
        }
        std::array<SmVector3d, 2> axes{};
        if (skew) {
            for (auto& v : axes) {
                if (!(std::cin >> v.x >> v.y >> v.z)) {
                    return 1;
                }
            }
        }
        std::array<SmVector3d, 4> endpoints{};
        if (replay) {
            if (!skew || support) {
                return 1;
            }
            for (auto& v : endpoints) {
                if (!(std::cin >> v.x >> v.y >> v.z)) {
                    return 1;
                }
            }
        }
        std::cout << id;
        Solve(
            context,
            order,
            count,
            axis,
            p,
            a,
            q,
            b,
            skew ? &axes : nullptr,
            replay ? &endpoints : nullptr,
            support,
            net);
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
