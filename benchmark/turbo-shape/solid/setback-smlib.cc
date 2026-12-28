/**
 * @file setback-smlib.cc
 * @brief Records the unmodified NVIDIA fillet executive's native corner geometry.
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

#include <chrono>
#include <iomanip>
#include <iostream>
#include <memory>
#include <stdexcept>

namespace {
/**
 * @brief Selects the three box edges incident on the exact vertex and requests a setback.
 * @param context NVIDIA allocation context.
 * @param body Native rectangular stock.
 * @param corner Requested vertex.
 * @param radius Circular section radius.
 * @param travel Distance assigned between corner discovery and the actual fillet solve.
 * @return The original status code.
 */
SmStatus Edit(SmContext& context, SmBrep& body, SmPoint3d corner, double radius, double travel) {
    SmTArray<SmEdge*> edges, selected;
    body.GetEdges(edges);
    SmVertex* vertex = nullptr;
    for (auto* edge : edges) {
        for (auto* v : {edge->GetStartVertex(), edge->GetEndVertex()}) {
            const auto p = v->GetPoint();
            if (p.x == corner.x && p.y == corner.y && p.z == corner.z) {
                selected.Add(edge);
                vertex = v;
            }
        }
    }
    if (!vertex || selected.GetSize() != 3) {
        throw std::runtime_error("box picks");
    }
    SmFilletExecutive exec(context);
    auto              code = exec.SetFilletParameters(
        &body, selected, SM_FSG_CIRCULAR, SM_FS_CONST_RADIUS, radius, nullptr, 0., 0., 0., 0.);
    if (code != SM_SUCCESS) {
        return code;
    }
    code = exec.CreateFilletCorners();
    if (code != SM_SUCCESS) {
        return code;
    }
    auto* target = exec.GetFilletCornerOfVertex(vertex);
    if (!target) {
        throw std::runtime_error("corner discovery");
    }
    target->SetSetBackDist(travel);
    return exec.DoFilleting();
}

/**
 * @brief Samples only the six quartic corner patches in their original parameter domains.
 * @param body Result of a successful fillet.
 */
void Report(SmBrep& body) {
    SmTArray<SmVertex*> vertices;
    SmTArray<SmFace*>   faces;
    SmTArray<SmEdge*>   edges;
    body.GetFaces(faces);
    body.GetEdges(edges);
    body.GetVertices(vertices);
    const bool manifold = body.IsManifoldSolid();
    std::cout << " " << manifold << " " << vertices.GetSize() << " " << edges.GetSize() << " "
              << faces.GetSize();
    if (!manifold) {
        return;
    }
    double               area, volume, mass;
    SmTArray<SmVector3d> moments;
    if (body.ComputePreciseProperties(
            1.e-9, SmPoint3d(0., 0., 0.), SmMassPropertyBehavior(), area, volume, mass, moments) !=
        SM_SUCCESS) {
        throw std::runtime_error("native mass");
    }
    std::cout << " " << volume << " " << area;
    for (auto* vertex : vertices) {
        const auto p = vertex->GetPoint();
        std::cout << " " << p.x << " " << p.y << " " << p.z;
    }
    for (auto* face : faces) {
        const auto* patch = dynamic_cast<const SmBSplineSurface*>(face->GetSurface());
        if (!patch || patch->GetDegree(SM_SP_U) != 4 || patch->GetDegree(SM_SP_V) != 4) {
            continue;
        }
        const auto domain = face->GetUVDomain();
        for (unsigned i = 0; i <= 8; ++i) {
            for (unsigned j = 0; j <= 8; ++j) {
                SmVector3d p;
                if (patch->Evaluate(
                        domain.Evaluate(i / 8., j / 8.), 0, 0, true, true, false, &p, false) !=
                    SM_SUCCESS) {
                    throw std::runtime_error("native sample");
                }
                std::cout << " " << p.x << " " << p.y << " " << p.z;
            }
        }
    }
}
}

/**
 * @brief Reads dimensions, corner bits, radius and travel. Keeps failure and manifold status
 * distinct.
 * @return Nonzero on a failed reference harness.
 */
int main() {
    SmContext context;
    std::cout << std::setprecision(17);
    double   x, y, z, radius, travel;
    unsigned corner;
    while (std::cin >> x >> y >> z >> corner >> radius >> travel) {
        auto                body = std::unique_ptr<SmBrep>(new (context) SmBrep());
        SmPrimitiveCreation make(body->GetInfiniteRegion());
        if (make.CreateBox(x, y, z, SmAxis2Placement()) != SM_SUCCESS) {
            throw std::runtime_error("native stock");
        }
        const SmPoint3d vertex(corner & 1 ? x : 0., corner & 2 ? y : 0., corner & 4 ? z : 0.);
        const auto      start  = std::chrono::steady_clock::now();
        const auto      status = Edit(context, *body, vertex, radius, travel);
        const auto      time   = std::chrono::steady_clock::now() - start;
        std::cout << std::chrono::duration<double, std::micro>(time).count() << " " << status;
        if (status == SM_SUCCESS) {
            Report(*body);
        }
        std::cout << std::endl;
    }
    return std::cin.eof() ? 0 : 1;
}
