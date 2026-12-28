/**
 * @file g2-corner-smlib.cc
 * @brief Captures the NVIDIA setback closure for circular and curvature-continuous rolls.
 */

#include <StdAfx.h>
#include <SmAxis2Placement.h>
#include <SmBSplineSurface.h>
#include <SmBrep.h>
#include <SmCurve.h>
#include <SmEdge.h>
#include <SmFace.h>
#include <SmFilletExecutive.h>
#include <SmPrimitiveCreation.h>
#include <SmVertex.h>

#include <iomanip>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {

/**
 * @brief Executes the original three-way setback with either circular or quintic sections.
 * @param context NVIDIA allocator.
 * @param stock Checked primitive.
 * @param pick Corner vertex coordinates.
 * @param radius Positive rolling radius.
 * @param distance Setback specified at the shared vertex.
 * @param curvature Enable curvature-continuous edge sections.
 * @return The original solver status.
 */
SmStatus Fillet(
    SmContext& context,
    SmBrep&    stock,
    SmPoint3d  pick,
    double     radius,
    double     distance,
    bool       curvature) {
    SmTArray<SmVertex*> vertices;
    stock.GetVertices(vertices);
    SmVertex* corner = nullptr;
    for (auto* v : vertices) {
        const auto p = v->GetPoint();
        if (p.x == pick.x && p.y == pick.y && p.z == pick.z) {
            corner = v;
        }
    }
    if (!corner) {
        throw std::runtime_error("missing native corner");
    }
    SmTArray<SmEdge*> all, edges;
    stock.GetEdges(all);
    for (auto* e : all) {
        if (e->GetStartVertex() == corner || e->GetEndVertex() == corner) {
            edges.Add(e);
        }
    }
    if (edges.GetSize() != 3) {
        throw std::runtime_error("invalid box valence");
    }
    SmFilletExecutive solve(context);
    const auto        setup = solve.SetFilletParameters(
        &stock,
        edges,
        curvature ? SM_FSG_BLEND_CURVE : SM_FSG_CIRCULAR,
        SM_FS_CONST_RADIUS,
        radius,
        nullptr,
        0.,
        0.,
        0.,
        0.,
        curvature ? 2 : 1,
        1.);
    if (setup != SM_SUCCESS) {
        return setup;
    }
    const auto discover = solve.CreateFilletCorners();
    if (discover != SM_SUCCESS) {
        return discover;
    }
    auto* target = solve.GetFilletCornerOfVertex(corner);
    if (!target) {
        throw std::runtime_error("undiscovered corner");
    }
    target->SetSetBackDist(distance);
    return solve.DoFilleting();
}

/**
 * @brief Captures all native cap controls, a regular sample grid and boundary derivatives.
 * @param body Original NVIDIA result.
 */
void Perimeter(SmBrep& body) {
    SmTArray<SmEdge*>   edges;
    SmTArray<SmVertex*> vertices;
    SmTArray<SmFace*>   faces;
    body.GetEdges(edges);
    body.GetVertices(vertices);
    body.GetFaces(faces);
    std::cout << ' ' << body.IsManifoldSolid() << ' ' << vertices.GetSize() << ' '
              << edges.GetSize() << ' ' << faces.GetSize();
    if (!body.IsManifoldSolid()) {
        return;
    }
    double               area, volume, mass;
    SmTArray<SmVector3d> moments;
    if (body.ComputePreciseProperties(
            1.e-9, SmPoint3d(0., 0., 0.), SmMassPropertyBehavior(), area, volume, mass, moments) !=
        SM_SUCCESS) {
        throw std::runtime_error("NVIDIA mass");
    }
    std::vector<SmFace*> patches;
    for (auto* face : faces) {
        const auto* surface = dynamic_cast<const SmBSplineSurface*>(face->GetSurface());
        if (!surface) {
            continue;
        }
        const auto degree = surface->GetDegree(SM_SP_U);
        if ((degree == 4 || degree == 6) && degree == surface->GetDegree(SM_SP_V)) {
            patches.push_back(face);
        }
    }
    std::cout << ' ' << volume << ' ' << area << ' ' << patches.size();
    for (auto* v : vertices) {
        const auto p = v->GetPoint();
        std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
    }
    for (auto* face : patches) {
        const auto* s = dynamic_cast<const SmBSplineSurface*>(face->GetSurface());
        const auto  u = s->GetNumberControlPoints(SM_SP_U), v = s->GetNumberControlPoints(SM_SP_V);
        std::cout << ' ' << s->GetDegree(SM_SP_U) << ' ' << u << ' ' << v;
        for (auto axis : {SM_SP_U, SM_SP_V}) {
            SmTArray<double> knots;
            SmTArray<ULONG>  multiplicity;
            if (s->GetKnots(axis, knots, &multiplicity) != SM_SUCCESS) {
                throw std::runtime_error("native cap knots");
            }
            for (unsigned i = 0; i < knots.GetSize(); ++i) {
                for (unsigned j = 0; j < multiplicity[i]; ++j) {
                    std::cout << ' ' << knots[i];
                }
            }
        }
        for (unsigned i = 0; i < u; ++i) {
            for (unsigned j = 0; j < v; ++j) {
                SmPoint3d p;
                double    w;
                if (s->GetControlPoint(SM_CP_HOMOGENEOUS_RATIONAL, i, j, p, w) != SM_SUCCESS) {
                    throw std::runtime_error("native cap controls");
                }
                std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z << ' ' << w;
            }
        }
        const auto domain = face->GetUVDomain();
        for (unsigned i = 0; i <= 8; ++i) {
            for (unsigned j = 0; j <= 8; ++j) {
                SmVector3d p;
                if (s->Evaluate(
                        domain.Evaluate(i / 8., j / 8.), 0, 0, true, true, false, &p, false) !=
                    SM_SUCCESS) {
                    throw std::runtime_error("native grid");
                }
                std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
            }
        }
        for (unsigned side = 0; side < 4; ++side) {
            for (double t : {.35, .5, .65}) {
                const double fixed = double(side % 2);
                const auto   uv = side < 2 ? domain.Evaluate(t, fixed) : domain.Evaluate(fixed, t);
                SmPoint3d    p;
                SmVector3d   du, dv, duv, duu, dvv;
                if (s->Evaluate2ndDerivatives(uv, true, true, p, du, dv, duv, duu, dvv) !=
                    SM_SUCCESS) {
                    throw std::runtime_error("native derivative");
                }
                for (const auto& d : {du, dv, duu, duv, dvv}) {
                    std::cout << ' ' << d.x << ' ' << d.y << ' ' << d.z;
                }
            }
        }
    }
}
}

/**
 * @brief Reads box dimensions, corner bits, radius, setback and the curvature switch.
 * @return Zero after a complete stream.
 */
int main() {
    SmContext context;
    double    x, y, z, radius, distance;
    unsigned  code, curvature;
    std::cout << std::setprecision(17);
    while (std::cin >> x >> y >> z >> code >> radius >> distance >> curvature) {
        std::unique_ptr<SmBrep> stock(new (context) SmBrep());
        SmPrimitiveCreation     make(stock->GetInfiniteRegion());
        if (make.CreateBox(x, y, z, SmAxis2Placement()) != SM_SUCCESS) {
            return 1;
        }
        const SmPoint3d p(code & 1 ? x : 0., code & 2 ? y : 0., code & 4 ? z : 0.);
        const auto      status = Fillet(context, *stock, p, radius, distance, curvature != 0);
        std::cout << status;
        if (status == SM_SUCCESS) {
            Perimeter(*stock);
        }
        std::cout << std::endl;
    }
    return std::cin.eof() ? 0 : 1;
}
