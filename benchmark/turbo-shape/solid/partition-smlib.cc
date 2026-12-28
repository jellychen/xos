/**
 * @file partition-smlib.cc
 * @brief Samples the original SMLib edge split on a fresh stock for each interior fraction.
 */
#include <StdAfx.h>
#include <SmAxis2Placement.h>
#include <SmBrep.h>
#include <SmEdge.h>
#include <SmFace.h>
#include <SmPrimitiveCreation.h>
#include <SmVertex.h>

#include <iomanip>
#include <iostream>
#include <memory>

namespace {
/**
 * @brief Splits the upper front edge and reports the unmodified native shell.
 * @param body Fresh axis-aligned box of size 16 by 8 by 4.
 * @param fraction Position from the left along the upper front.
 * @return True for a successful invocation including mass integration.
 */
bool Measure(SmBrep& body, double fraction) {
    SmTArray<SmEdge*> edges;
    body.GetEdges(edges);
    for (auto* edge : edges) {
        double    u, distance;
        SmBoolean found = FALSE;
        if (edge->ClosestPoint(SmPoint3d(16. * fraction, 0., 4.), found, u, distance) !=
                SM_SUCCESS ||
            !found || distance > 1.e-9) {
            continue;
        }
        SmEdge *  a = nullptr, *b = nullptr;
        SmVertex* vertex       = nullptr;
        body.m_bEditingEnabled = TRUE;
        const auto status      = body.MakeVertexSplitEdge(edge, u, a, b, vertex);
        body.m_bEditingEnabled = FALSE;
        if (status != SM_SUCCESS || !a || !b || !vertex) {
            return false;
        }
        SmTArray<SmFace*>   faces;
        SmTArray<SmEdge*>   split;
        SmTArray<SmVertex*> points;
        body.GetEdges(split);
        body.GetVertices(points);
        body.GetFaces(faces);
        double               area, volume, mass;
        SmTArray<SmVector3d> moments;
        if (body.ComputePreciseProperties(
                1.e-9,
                SmPoint3d(0., 0., 0.),
                SmMassPropertyBehavior(),
                area,
                volume,
                mass,
                moments) != SM_SUCCESS) {
            return false;
        }
        const auto p = vertex->GetPoint();
        std::cout << fraction << ' ' << int(body.IsManifoldSolid()) << ' ' << points.GetSize()
                  << ' ' << split.GetSize() << ' ' << faces.GetSize() << ' ' << p.x << ' ' << p.y
                  << ' ' << p.z << ' ' << area << ' ' << volume << '\n';
        return true;
    }
    return false;
}
}

/**
 * @brief Generates reproducible reference rows without linking the local kernel.
 * @return Zero only after all samples are written.
 */
int main() {
    SmContext context;
    std::cout << std::setprecision(17);
    for (unsigned i = 1; i < 257; ++i) {
        std::unique_ptr<SmBrep> body(new (context) SmBrep());
        SmPrimitiveCreation     factory(body->GetInfiniteRegion());
        if (factory.CreateBox(16., 8., 4., SmAxis2Placement()) != SM_SUCCESS ||
            !Measure(*body, double(i) / 257.)) {
            return 1;
        }
    }
    return 0;
}
