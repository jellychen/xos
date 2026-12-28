/**
 * @file carry-smlib.cc
 * @brief Measures the pinned SMLib wall bevel directly and after extending its seat.
 */

#include <StdAfx.h>
#include <SmAxis2Placement.h>
#include <SmBrep.h>
#include <SmEdge.h>
#include <SmEdgeuse.h>
#include <SmFace.h>
#include <SmFilletExecutive.h>
#include <SmLine.h>
#include <SmMerge.h>
#include <SmPrimitiveCreation.h>
#include <SmVertex.h>

#include <array>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <memory>
#include <numbers>
#include <stdexcept>

namespace {

using Stock = std::unique_ptr<SmBrep>;

/**
 * @brief Sweeps a wall and plate in an independent native topology.
 * @param context Reference allocator.
 * @param angle Angle of the wall in radians.
 * @param width Width of the horizontal plate beside the wall.
 * @return Checked reference body.
 */
Stock Plate(SmContext& context, double angle, double width) {
    const double                   x = 20. + 20. * std::cos(angle), y = 10. + 20. * std::sin(angle);
    const std::array<SmPoint3d, 6> points{
        {{0., 0., 0.},
         {20. + width, 0., 0.},
         {20. + width, 10., 0.},
         {20., 10., 0.},
         {x, y, 0.},
         {0., y, 0.}}
    };
    SmTArray<SmCurve*> edges;
    for (std::size_t i = 0; i < points.size(); ++i) {
        edges.Add(new (context) SmLine(points[i], points[(i + 1) % points.size()], 3, &context));
    }
    Stock               stock(new (context) SmBrep());
    SmPrimitiveCreation make(stock->GetInfiniteRegion());
    if (make.CreateLinearSweep(edges, SmVector3d(0., 0., 1.), 20., 1, TRUE, FALSE) != SM_SUCCESS ||
        !stock->IsManifoldSolid()) {
        throw std::runtime_error("SMLib plate");
    }
    return stock;
}

/**
 * @brief Executes only the native linear constant-radius section and checks the face order.
 * @param context Reference allocator.
 * @param stock Mutable native plate.
 * @param angle Wall angle in radians.
 * @param distance Equal setback on both faces.
 * @return Unmodified native status code.
 */
int Bevel(SmContext& context, SmBrep& stock, double angle, double distance) {
    SmTArray<SmEdge*> edges, picked;
    stock.GetEdges(edges);
    for (unsigned i = 0; i < edges.GetSize(); ++i) {
        double    t, off;
        SmBoolean found = FALSE;
        if (edges[i]->ClosestPoint(SmPoint3d(20., 10., 10.), found, t, off) == SM_SUCCESS &&
            found && off < 1.e-6) {
            picked.Add(edges[i]);
        }
    }
    if (picked.GetSize() != 1 || !picked[0]->GetBlendEdgeuse()) {
        throw std::runtime_error("SMLib missing edge");
    }
    SmTArray<SmVertex*> vertices;
    picked[0]->GetBlendEdgeuse()->GetFace()->GetVertices(vertices);
    bool wall = false;
    for (unsigned i = 0; i < vertices.GetSize(); ++i) {
        wall |= vertices[i]->GetPoint().y > 10. + 1.e-6;
    }
    if (!wall) {
        throw std::runtime_error("SMLib first face changed");
    }

    SmFilletExecutive exec(context);
    const double      radius = distance * std::tan(.5 * angle);
    const auto        status = exec.SetFilletParameters(
        &stock, picked, SM_FSG_LINEAR, SM_FS_CONST_RADIUS, radius, nullptr, 0., 0., 0., 0.);
    return status == SM_SUCCESS ? exec.DoFillet() : status;
}

/**
 * @brief Retains material up to the original plane x=30 using the reference Boolean.
 * @param context Reference allocator.
 * @param stock Extended and beveled stock.
 * @return Whether SMLib returned its regularized intersection in the first operand.
 */
bool Clip(SmContext& context, SmBrep& stock) {
    Stock               box(new (context) SmBrep());
    SmPrimitiveCreation make(box->GetInfiniteRegion());
    if (make.CreateBox(
            130., 200., 70., SmAxis2Placement(-100., -100., -10., 1., 0., 0., 0., 1., 0.)) !=
        SM_SUCCESS) {
        return false;
    }
    SmMerge merge(context, &stock, box.release());
    SmBrep* result = nullptr;
    return merge.ManifoldBoolean(SM_BO_INTERSECTION, result) == SM_SUCCESS && result == &stock;
}

/**
 * @brief Emits all vertex positions, edge and face counts, surface area and volume.
 * @param body Closed native result.
 */
void Measure(SmBrep& body) {
    SmTArray<SmVertex*> vertices;
    SmTArray<SmEdge*>   edges;
    SmTArray<SmFace*>   faces;
    body.GetVertices(vertices);
    body.GetEdges(edges);
    body.GetFaces(faces);
    double               area, volume, mass;
    SmTArray<SmVector3d> moments;
    if (!body.IsManifoldSolid() ||
        body.ComputePreciseProperties(
            1.e-9, SmPoint3d(0., 0., 0.), SmMassPropertyBehavior(), area, volume, mass, moments) !=
            SM_SUCCESS ||
        !(volume > 0. && area > 0.)) {
        throw std::runtime_error("SMLib body check");
    }
    std::cout << ' ' << vertices.GetSize() << ' ' << edges.GetSize() << ' ' << faces.GetSize()
              << ' ' << area << ' ' << volume;
    for (unsigned i = 0; i < vertices.GetSize(); ++i) {
        const auto p = vertices[i]->GetPoint();
        std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
    }
    std::cout << '\n';
}

}

/**
 * @brief Prints the original refusal separately from the extended construction.
 * @return Zero for an ordered input stream of equal chamfers.
 */
int main() {
    SmContext context;
    std::cout << std::setprecision(17);
    int    id, mode, flip;
    double wedge, d, second;
    while (std::cin >> id) {
        if (!(std::cin >> wedge >> mode >> d >> second >> flip) || mode != 0 || wedge < 90. ||
            wedge > 135.) {
            return 1;
        }
        const double angle  = wedge * std::numbers::pi / 180.;
        auto         stock  = Plate(context, angle, 10.);
        const int    direct = Bevel(context, *stock, angle, d);
        std::cout << id << ' ' << direct;
        if (direct != SM_SUCCESS) {
            const double size  = std::hypot(30., 10. + 20. * std::sin(angle), 20.);
            stock              = Plate(context, angle, 4. * (size + d));
            const int extended = Bevel(context, *stock, angle, d);
            if (extended != SM_SUCCESS) {
                std::cout << " refused\n";
                continue;
            }
            if (!Clip(context, *stock)) {
                throw std::runtime_error("SMLib clipping");
            }
        }
        Measure(*stock);
    }
    return std::cin.eof() ? 0 : 1;
}
