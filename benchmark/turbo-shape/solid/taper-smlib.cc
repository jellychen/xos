/**
 * @file taper-smlib.cc
 * @brief Runs NVIDIA's native variable-radius solver on the narrowing SolidCraft ledge.
 */

#include <StdAfx.h>
#include <nurbs.h>
#include <SmBSplineCurve.h>
#include <SmBrep.h>
#include <SmEdge.h>
#include <SmFace.h>
#include <SmFilletExecutive.h>
#include <SmLine.h>
#include <SmMerge.h>
#include <SmPrimitiveCreation.h>
#include <SmVertex.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <memory>

namespace {
using Stock = std::unique_ptr<SmBrep>;
using Radii = std::array<double, 11>;

/**
 * @brief Extrudes one of the two original trapezoids in the positive Z direction.
 * @param context Native allocator.
 * @param profile Four ordered corners at the base height.
 * @param height Extrusion distance.
 * @return An owned closed primitive or an empty pointer if the native sweep fails.
 */
Stock Sweep(SmContext& context, const std::array<SmPoint3d, 4>& profile, double height) {
    Stock               body(new (context) SmBrep());
    SmPrimitiveCreation make(body->GetInfiniteRegion());
    SmTArray<SmCurve*>  edges;
    for (unsigned i = 0; i < 4; ++i) {
        edges.Add(new (context) SmLine(profile[i], profile[(i + 1) % 4], 3, &context));
    }
    if (make.CreateLinearSweep(edges, SmVector3d(0., 0., 1.), height, 1, TRUE, FALSE) !=
            SM_SUCCESS ||
        !body->IsManifoldSolid()) {
        return {};
    }
    return body;
}

/**
 * @brief Unites the original plate and the wall sharing its sloping back face.
 * @param context Native allocator.
 * @param y Narrow plate width at X equal to forty.
 * @return A fresh SMLib B-rep or an empty pointer on failure.
 */
Stock Ledge(SmContext& context, double y) {
    auto plate = Sweep(
        context,
        {
            {{0., 0., 0.}, {40., 0., 0.}, {40., y, 0.}, {0., 20., 0.}}
    },
        15.);
    auto wall = Sweep(
        context,
        {
            {{0., 20., -15.}, {40., y, -15.}, {40., 30., -15.}, {0., 30., -15.}}
    },
        45.);
    if (!plate || !wall) {
        std::cout << "sweep-failed";
        return {};
    }
    SmMerge    merge(context, plate.get(), wall.release());
    SmBrep*    result = nullptr;
    const auto status = merge.ManifoldBoolean(SM_BO_UNION, result);
    if (status != SM_SUCCESS || result != plate.get()) {
        std::cout << "union-failed " << status;
        return {};
    }
    return plate;
}

/**
 * @brief Reports SMLib topology and exact mass property queries without substituting formulas.
 * @param body Native result to inspect.
 * @return Measured volume or zero for invalid bodies.
 */
double Measure(SmBrep& body) {
    SmTArray<SmVertex*> vertices;
    SmTArray<SmEdge*>   edges;
    SmTArray<SmFace*>   faces;
    body.GetVertices(vertices);
    body.GetEdges(edges);
    body.GetFaces(faces);
    const auto manifold = body.IsManifoldSolid();
    std::cout << (manifold ? "closed" : "open") << ' ' << vertices.GetSize() << ' '
              << edges.GetSize() << ' ' << faces.GetSize();
    SmTArray<SmVector3d> moments;
    double               area, volume, mass;
    if (!manifold ||
        body.ComputePreciseProperties(
            1.e-9, SmPoint3d(0., 0., 0.), SmMassPropertyBehavior(), area, volume, mass, moments) !=
            SM_SUCCESS) {
        std::cout << " no-properties";
        return 0.;
    }
    std::cout << ' ' << area << ' ' << volume;
    return volume;
}

/**
 * @brief Applies the clamped cubic law in the requested physical direction.
 * @param context Native allocator.
 * @param body Stock ledge.
 * @param start X coordinate of the law origin.
 * @param radii Original SolidCore control values.
 */
void Round(SmContext& context, SmBrep& body, double start, Radii radii) {
    SmTArray<SmEdge*> edges, selected;
    body.GetEdges(edges);
    for (auto* edge : edges) {
        double    t, distance;
        SmBoolean found = FALSE;
        if (edge->ClosestPoint(SmPoint3d(20., 0., 15.), found, t, distance) == SM_SUCCESS &&
            found && distance < 1.e-6) {
            selected.Add(edge);
        }
    }
    if (selected.GetSize() != 1) {
        std::cout << "pick-failed " << selected.GetSize();
        return;
    }

    const double first = selected[0]->GetStartVertex()->GetPoint().x;
    std::cout << "start " << first << ' ';
    if (std::abs(first - start) > 1.e-6) {
        std::ranges::reverse(radii);
    }
    std::array<gw_CPOINT, 11> controls{};
    for (std::size_t i = 0; i < controls.size(); ++i) {
        controls[i].x = radii[i];
        controls[i].w = 1.;
    }
    std::array<double, 15> knots{};
    for (unsigned i = 0; i < knots.size(); ++i) {
        knots[i] = std::clamp((double(i) - 3.) / 8., 0., 1.);
    }
    auto* curve =
        new (context) SmBSplineCurve(3, 10, 14, 3, controls.data(), knots.data(), &context);
    SmBSplineFilletLaw law(curve, SmExtent1d(0., 1.));
    SmFilletExecutive  executive(context);
    const auto         setup = executive.SetFilletParameters(
        &body,
        selected,
        SM_FSG_CIRCULAR,
        SM_FS_VARIABLE_RADIUS,
        radii.front(),
        &law,
        0.,
        0.,
        0.,
        0.);
    if (setup != SM_SUCCESS) {
        std::cout << "setup-failed " << setup;
        return;
    }
    const auto status = executive.DoFillet();
    if (status != SM_SUCCESS) {
        std::cout << "fillet-failed " << status;
        return;
    }
    std::cout << "out ";
    Measure(body);
}
}

/**
 * @brief Runs one fresh ledge per row of the SolidCraft control stream.
 * @return Zero for an untruncated input stream, even if native fillets are refused.
 */
int main() {
    SmContext context;
    std::cout << std::setprecision(17);
    double y, request, start;
    while (std::cin >> y >> request >> start) {
        Radii radii{};
        for (auto& r : radii) {
            if (!(std::cin >> r)) {
                return 1;
            }
        }
        std::cout << y << ' ' << request << ' ' << start << " in ";
        auto ledge = Ledge(context, y);
        if (ledge) {
            const auto volume = Measure(*ledge);
            std::cout << ' ';
            if (std::abs(volume - (42000. - 600. * y)) > 1.e-6) {
                std::cout << "input-volume-mismatch";
            } else {
                Round(context, *ledge, start, radii);
            }
        }
        std::cout << std::endl;
    }
    return std::cin.eof() ? 0 : 1;
}
