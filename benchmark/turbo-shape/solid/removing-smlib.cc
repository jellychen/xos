/**
 * @file removing-smlib.cc
 * @brief Records the one-pass NVIDIA operation separately from SolidCore's WR-634 extension.
 */

#include <StdAfx.h>
#include <SmAxis2Placement.h>
#include <SmBrep.h>
#include <SmEdge.h>
#include <SmEdgeuse.h>
#include <SmFace.h>
#include <SmFilletExecutive.h>
#include <SmPrimitiveCreation.h>
#include <SmVertex.h>

#include <iomanip>
#include <iostream>
#include <memory>
#include <stdexcept>

namespace {

/**
 * @brief Reports the unmodified one-pass status, topology, mass and vertices on success.
 * @param stock Original NVIDIA box.
 * @param picks Requested physical edges.
 * @param radius Radius sent to the standard executive.
 * @param context Original allocator.
 */
void Solve(SmBrep& stock, SmTArray<SmEdge*>& picks, double radius, SmContext& context) {
    SmFilletExecutive solver(context);
    auto              status = solver.SetFilletParameters(
        &stock, picks, SM_FSG_CIRCULAR, SM_FS_CONST_RADIUS, radius, nullptr, 0., 0., 0., 0.);
    if (status == SM_SUCCESS) {
        status = solver.DoFillet();
    }
    if (status != SM_SUCCESS) {
        std::cout << " refused " << status;
        return;
    }
    SmTArray<SmVertex*> vertices;
    SmTArray<SmEdge*>   edges;
    SmTArray<SmFace*>   faces;
    stock.GetVertices(vertices);
    stock.GetEdges(edges);
    stock.GetFaces(faces);
    double               area, volume, mass;
    SmTArray<SmVector3d> moments;
    if (stock.ComputePreciseProperties(
            1.e-9, SmPoint3d(0., 0., 0.), SmMassPropertyBehavior(), area, volume, mass, moments) !=
        SM_SUCCESS) {
        std::cout << " invalid-properties";
        return;
    }
    std::cout << " ok " << (stock.IsManifoldSolid() ? "true" : "false") << ' ' << vertices.GetSize()
              << ' ' << edges.GetSize() << ' ' << faces.GetSize() << ' ' << area << ' ' << volume
              << " unknown";
    for (const auto* vertex : vertices) {
        const auto p = vertex->GetPoint();
        std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
    }
}
}

/**
 * @brief Runs the native standard executive with its default corner behavior.
 * @return Zero for a complete stream.
 */
int main() {
    unsigned  id, turn, n;
    double    x, y, z, radius;
    SmContext context;
    std::cout << std::setprecision(17);
    while (std::cin >> id) {
        if (!(std::cin >> x >> y >> z >> radius >> turn >> n) || !n || n > 12 || turn > 3) {
            return 1;
        }
        std::unique_ptr<SmBrep> stock(new (context) SmBrep());
        SmPrimitiveCreation     make(stock->GetInfiniteRegion());
        if (make.CreateBox(x, y, z, SmAxis2Placement()) != SM_SUCCESS) {
            return 1;
        }
        SmTArray<SmEdge*> all, picks;
        stock->GetEdges(all);
        for (unsigned i = 0; i < n; ++i) {
            double a, b, c;
            if (!(std::cin >> a >> b >> c)) {
                return 1;
            }
            for (auto* edge : all) {
                double    parameter, distance;
                SmBoolean found = FALSE;
                if (edge->ClosestPoint(SmPoint3d(a, b, c), found, parameter, distance) ==
                        SM_SUCCESS &&
                    found && distance < 1.e-8) {
                    picks.Add(edge);
                }
            }
            if (picks.GetSize() != i + 1) {
                throw std::runtime_error("ambiguous native selection");
            }
        }
        std::cout << id;
        Solve(*stock, picks, radius, context);
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
