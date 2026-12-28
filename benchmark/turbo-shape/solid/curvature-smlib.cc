/**
 * @file curvature-smlib.cc
 * @brief Exercises the pinned SMLib G2 fillet executive on native box edges.
 */

#include <StdAfx.h>
#include <SmAxis2Placement.h>
#include <SmBSplineSurface.h>
#include <SmBrep.h>
#include <SmEdge.h>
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
 * @brief Runs a constant radius blend-curve section with continuous second derivatives.
 * @param context SMLib allocator.
 * @param body Original B-rep.
 * @param pick Point on the desired edge.
 * @param radius Ball radius defining the contact rails.
 * @param scale NVIDIA cross-section derivative multiplier.
 * @return True on a successful edit.
 */
bool Blend(SmContext& context, SmBrep& body, SmPoint3d pick, double radius, double scale) {
    SmTArray<SmEdge*> edges, selected;
    body.GetEdges(edges);
    for (auto* edge : edges) {
        double    t, distance;
        SmBoolean found = FALSE;
        if (edge->ClosestPoint(pick, found, t, distance) == SM_SUCCESS && found &&
            distance < 1.e-6) {
            selected.Add(edge);
        }
    }
    if (selected.GetSize() != 1) {
        return false;
    }
    SmFilletExecutive solve(context);
    return solve.SetFilletParameters(
               &body,
               selected,
               SM_FSG_BLEND_CURVE,
               SM_FS_CONST_RADIUS,
               radius,
               nullptr,
               0.,
               0.,
               0.,
               0.,
               2,
               scale) == SM_SUCCESS &&
           solve.DoFillet() == SM_SUCCESS;
}

/**
 * @brief Writes the original geometry before any comparison or resampling.
 * @param body Completed native box edit.
 */
void Emit(SmBrep& body) {
    SmTArray<SmFace*>   faces;
    SmTArray<SmEdge*>   edges;
    SmTArray<SmVertex*> vertices;
    body.GetFaces(faces);
    body.GetEdges(edges);
    body.GetVertices(vertices);
    double               area, volume, mass;
    SmTArray<SmVector3d> moments;
    if (body.ComputePreciseProperties(
            1.e-9, SmPoint3d(0., 0., 0.), SmMassPropertyBehavior(), area, volume, mass, moments) !=
        SM_SUCCESS) {
        std::cout << "properties\n";
        return;
    }
    std::cout << (body.IsManifoldSolid() ? "ok" : "open") << ' ' << vertices.GetSize() << ' '
              << edges.GetSize() << ' ' << faces.GetSize() << ' ' << area << ' ' << volume;
    for (auto* vertex : vertices) {
        const auto p = vertex->GetPoint();
        std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
    }
    for (auto* face : faces) {
        const auto* s = dynamic_cast<const SmBSplineSurface*>(face->GetSurface());
        if (!s) {
            continue;
        }
        const auto nu = s->GetNumberControlPoints(SM_SP_U), nv = s->GetNumberControlPoints(SM_SP_V);
        const auto box = face->GetUVDomain();
        std::cout << ' ' << s->GetDegree(SM_SP_U) << ' ' << s->GetDegree(SM_SP_V) << ' ' << nu
                  << ' ' << nv << ' ' << box.GetMin().x << ' ' << box.GetMax().x << ' '
                  << box.GetMin().y << ' ' << box.GetMax().y;
        for (unsigned j = 0; j < nv; ++j) {
            for (unsigned i = 0; i < nu; ++i) {
                SmPoint3d p;
                double    w;
                if (s->GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL, i, j, p, w) != SM_SUCCESS) {
                    throw std::runtime_error("missing SMLib control");
                }
                std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z << ' ' << w;
            }
        }
    }
    std::cout << '\n';
}
}

/**
 * @brief Runs one fresh B-rep per request and prints unmodified native results.
 * @return Zero when all inputs were read.
 */
int main() {
    SmContext context;
    std::cout << std::setprecision(17);
    double x, y, z, px, py, pz, radius, scale;
    while (std::cin >> x >> y >> z >> px >> py >> pz >> radius >> scale) {
        std::unique_ptr<SmBrep> body(new (context) SmBrep());
        SmPrimitiveCreation     factory(body->GetInfiniteRegion());
        if (factory.CreateBox(x, y, z, SmAxis2Placement()) != SM_SUCCESS) {
            return 1;
        }
        if (Blend(context, *body, SmPoint3d(px, py, pz), radius, scale)) {
            Emit(*body);
        } else {
            std::cout << "rejected\n";
        }
        std::cout.flush();
    }
    return 0;
}
